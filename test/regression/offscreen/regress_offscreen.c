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
#include "../../testautomation_memory.h"
#include "../checkedmemory.h"

#ifdef SDL_VIDEO_VULKAN

static struct
{
    bool installed;
    bool loaded;
    bool missing_surface_extension;
    int calls_after_unload;
} fakevulkan;

static VKAPI_ATTR VkResult VKAPI_CALL fake_vkEnumerateInstanceExtensionProperties(const char *layer, uint32_t *count, VkExtensionProperties *properties)
{
    if (!fakevulkan.loaded) {
        ++fakevulkan.calls_after_unload;
    }
    if (properties) {
        SDL_memset(properties, 0, *count * sizeof(*properties));
        SDL_strlcpy(properties[0].extensionName, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME, sizeof(properties[0].extensionName));
        if (!fakevulkan.missing_surface_extension) {
            SDL_strlcpy(properties[1].extensionName, VK_KHR_SURFACE_EXTENSION_NAME, sizeof(properties[1].extensionName));
        }
    } else {
        *count = fakevulkan.missing_surface_extension ? 1 : 2;
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL fake_vkGetInstanceProcAddr(VkInstance instance, const char *name)
{
    if (SDL_strcmp(name, "vkEnumerateInstanceExtensionProperties") == 0) {
        return (PFN_vkVoidFunction)fake_vkEnumerateInstanceExtensionProperties;
    }
    return NULL;
}

#endif /* SDL_VIDEO_VULKAN */

static SDL_SharedObject *FakeLoadObject(const char *name)
{
#ifdef SDL_VIDEO_VULKAN
    if (SDL_strstr(name, "vulkan")) {
        if (!fakevulkan.installed) {
            SDL_SetError("%s is not installed", name);
            return NULL;
        }
        fakevulkan.loaded = true;
        return (SDL_SharedObject *)&fakevulkan;
    }
#endif
    return (SDL_SharedObject *)&fakeegl;
}

static SDL_FunctionPointer FakeLoadFunction(SDL_SharedObject *handle, const char *name)
{
#ifdef SDL_VIDEO_VULKAN
    if (handle == (SDL_SharedObject *)&fakevulkan) {
        return (SDL_strcmp(name, "vkGetInstanceProcAddr") == 0) ? (SDL_FunctionPointer)fake_vkGetInstanceProcAddr : NULL;
    }
#endif
    return (SDL_FunctionPointer)fake_eglGetProcAddress(name);
}

static void FakeUnloadObject(SDL_SharedObject *handle)
{
#ifdef SDL_VIDEO_VULKAN
    if (handle == (SDL_SharedObject *)&fakevulkan) {
        fakevulkan.loaded = false;
    }
#endif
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

    REQUIRE(InstallCheckedMemory());
    Init();
    window = CreateOpenGLWindow(64, 64, 0);
    context = CreateContext(window);
    SDL_SetError("allocate the memory for errors");

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        SDL_Window *another;
        int allocations;

        printf("%s\n", tests[i].error);
        SDL_EGL_SetAttributeCallbacks(NULL, tests[i].surface_callback, tests[i].context_callback, NULL);
        allocations = GetNumCheckedBlocks();
        if (tests[i].context_callback) {
            CHECK(SDL_GL_CreateContext(window) == NULL);
        } else {
            /* This is what drivers with real windows do when they create one */
            CHECK(SDL_EGL_CreateSurface(SDL_GetVideoDevice(), window, (NativeWindowType)0) == EGL_NO_SURFACE);
        }
        CHECK_STRING(SDL_GetError(), tests[i].error);
        CHECK_INT(GetNumCheckedBlocks(), allocations);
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

/* ---- Resized windows ---- */

/* Checks the size of the surface that is current on this thread */
#define CHECK_SURFACE(w, h) CheckSurface(__LINE__, w, h)

static void CheckSurface(int line, int w, int h)
{
    const FakeEGLSurface *surface = FakeEGL_GetThread()->surface;

    if (!surface || !surface->exists || surface->w != w || surface->h != h) {
        ++regression_failures;
        printf("%s:%d: check failed: ", __FILE__, line);
        if (surface) {
            printf("the current surface is %dx%d%s, expected %dx%d\n", surface->w, surface->h, surface->exists ? "" : " and was destroyed", w, h);
        } else {
            printf("there is no current surface, expected %dx%d\n", w, h);
        }
        fflush(stdout);
    }
}

static void resized_window(void)
{
    SDL_Window *window;
    SDL_Window *another;
    SDL_GLContext context;
    const FakeEGLSurface *surface;

    Init();
    window = CreateOpenGLWindow(64, 48, SDL_WINDOW_RESIZABLE);

    printf("before there is a context\n");
    CHECK(SDL_SetWindowSize(window, 80, 60));
    context = CreateContext(window);
    CHECK_SURFACE(80, 60);

    printf("while the window is current\n");
    CHECK(SDL_SetWindowSize(window, 200, 100));
    CHECK_SURFACE(200, 100);
    CHECK(FakeEGL_GetThread()->context == (FakeEGLContext *)context);
    CHECK(SDL_GL_SwapWindow(window));
    CHECK_SURFACE(200, 100);

    printf("while no window is current\n");
    CHECK(SDL_GL_MakeCurrent(NULL, NULL));
    CHECK(SDL_SetWindowSize(window, 300, 10));
    CHECK(FakeEGL_GetThread()->surface == NULL);
    CHECK(FakeEGL_GetThread()->context == NULL);
    CHECK(SDL_GL_MakeCurrent(window, context));
    CHECK_SURFACE(300, 10);
    CHECK(SDL_GL_SwapWindow(window));

    printf("while another window is current\n");
    another = CreateOpenGLWindow(32, 32, 0);
    CHECK(SDL_GL_MakeCurrent(another, context));
    CHECK_SURFACE(32, 32);
    CHECK(SDL_SetWindowSize(window, 50, 40));
    CHECK_SURFACE(32, 32);
    CHECK(SDL_GL_MakeCurrent(window, context));
    CHECK_SURFACE(50, 40);
    SDL_DestroyWindow(another);

    printf("without a new size\n");
    surface = FakeEGL_GetThread()->surface;
    CHECK(SDL_SetWindowSize(window, 50, 40));
    CHECK(SDL_GL_SwapWindow(window));
    CHECK(FakeEGL_GetThread()->surface == surface);

    /* The old ones were destroyed */
    CHECK_INT(fakeegl.num_surfaces, 1);
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    CHECK_INT(fakeegl.num_surfaces, 0);
    SDL_Quit();
}

static void fullscreen_window(void)
{
    SDL_Window *window;
    SDL_GLContext context;
    const SDL_DisplayMode *mode;

    Init();
    mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    REQUIRE(mode != NULL);

    window = CreateOpenGLWindow(64, 48, 0);
    context = CreateContext(window);
    CHECK_SURFACE(64, 48);
    CHECK(SDL_SetWindowFullscreen(window, true));
    CHECK_SURFACE(mode->w, mode->h);
    CHECK(SDL_SetWindowFullscreen(window, false));
    CHECK_SURFACE(64, 48);
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);

    printf("created as fullscreen window\n");
    window = CreateOpenGLWindow(64, 48, SDL_WINDOW_FULLSCREEN);
    context = CreateContext(window);
    CHECK_SURFACE(mode->w, mode->h);
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);

    CHECK_INT(fakeegl.num_surfaces, 0);
    SDL_Quit();
}

static void resize_while_fullscreen(void)
{
    SDL_Window *window;
    SDL_GLContext context;
    const SDL_DisplayMode *mode;
    int w = 0, h = 0;

    Init();
    mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    REQUIRE(mode != NULL);

    window = CreateOpenGLWindow(64, 48, 0);
    context = CreateContext(window);
    CHECK(SDL_SetWindowFullscreen(window, true));

    /* This has no effect */
    CHECK(SDL_SetWindowSize(window, 200, 100));
    SDL_GetWindowSize(window, &w, &h);
    CHECK_INT(w, mode->w);
    CHECK_INT(h, mode->h);
    CHECK_SURFACE(mode->w, mode->h);

    CHECK(SDL_SetWindowFullscreen(window, false));
    SDL_GetWindowSize(window, &w, &h);
    CHECK_INT(w, 64);
    CHECK_INT(h, 48);
    CHECK_SURFACE(64, 48);

    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

typedef struct RenderThreadData
{
    SDL_Window *window;
    SDL_GLContext context;
    SDL_Semaphore *is_current;
    SDL_Semaphore *is_resized;
} RenderThreadData;

static int SDLCALL RenderThread(void *userdata)
{
    RenderThreadData *data = (RenderThreadData *)userdata;

    CHECK(SDL_GL_MakeCurrent(data->window, data->context));
    CHECK_SURFACE(64, 48);
    SDL_SignalSemaphore(data->is_current);
    SDL_WaitSemaphore(data->is_resized);

    /* The frame that is being drawn isn't affected, but the next one is */
    CHECK_SURFACE(64, 48);
    CHECK(SDL_GL_SwapWindow(data->window));
    CHECK_SURFACE(200, 100);
    CHECK(FakeEGL_GetThread()->context == (FakeEGLContext *)data->context);
    CHECK(SDL_GL_SwapWindow(data->window));

    CHECK(SDL_GL_MakeCurrent(NULL, NULL));
    return 0;
}

static void window_resized_on_other_thread(void)
{
    RenderThreadData data;
    SDL_Thread *thread;

    Init();
    data.window = CreateOpenGLWindow(64, 48, 0);
    data.context = CreateContext(data.window);
    data.is_current = SDL_CreateSemaphore(0);
    data.is_resized = SDL_CreateSemaphore(0);
    CHECK(SDL_GL_MakeCurrent(NULL, NULL));

    thread = SDL_CreateThread(RenderThread, "render", &data);
    REQUIRE(thread != NULL);
    SDL_WaitSemaphore(data.is_current);
    CHECK(SDL_SetWindowSize(data.window, 200, 100));
    CHECK(FakeEGL_GetThread()->context == NULL);
    SDL_SignalSemaphore(data.is_resized);
    SDL_WaitThread(thread, NULL);

    CHECK_INT(fakeegl.num_surfaces, 1);
    SDL_DestroySemaphore(data.is_current);
    SDL_DestroySemaphore(data.is_resized);
    SDL_GL_DestroyContext(data.context);
    SDL_DestroyWindow(data.window);
    SDL_Quit();
}

static void resize_after_attributes_changed(void)
{
    SDL_Window *window;
    SDL_GLContext context;

    Init();
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 16);
    window = CreateOpenGLWindow(64, 48, 0);
    context = CreateContext(window);

    /* The new surface still has to work with the context of the window */
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    CHECK(SDL_SetWindowSize(window, 200, 100));
    CHECK_SURFACE(200, 100);
    REQUIRE(FakeEGL_GetThread()->surface != NULL);
    CHECK_INT(FakeEGL_GetThread()->surface->config->depth_size, 16);
    CHECK(SDL_GL_SwapWindow(window));

    CHECK_INT(fakeegl.num_surfaces, 1);
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

static void failed_resize(void)
{
    SDL_Window *window;
    SDL_GLContext context;

    Init();
    window = CreateOpenGLWindow(64, 48, 0);
    context = CreateContext(window);

    /* The window goes on using the old surface */
    fakeegl.fail_surfaces = true;
    CHECK(SDL_SetWindowSize(window, 200, 100));
    CHECK_SURFACE(64, 48);
    CHECK(SDL_GL_SwapWindow(window));
    CHECK_SURFACE(64, 48);

    fakeegl.fail_surfaces = false;
    CHECK(SDL_GL_SwapWindow(window));
    CHECK_SURFACE(200, 100);

    CHECK_INT(fakeegl.num_surfaces, 1);
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* ---- Contexts without a window ---- */

static void context_without_window(void)
{
    SDL_Window *window;
    SDL_GLContext context;

    Init();
    window = CreateOpenGLWindow(64, 48, 0);
    context = CreateContext(window);

    CHECK(SDL_GL_MakeCurrent(NULL, context));
    CHECK(SDL_GL_GetCurrentContext() == context);
    CHECK(SDL_GL_GetCurrentWindow() == NULL);
    CHECK(FakeEGL_GetThread()->context == (FakeEGLContext *)context);
    CHECK(FakeEGL_GetThread()->surface == NULL);

    CHECK(SDL_GL_MakeCurrent(window, context));
    CHECK(FakeEGL_GetThread()->context == (FakeEGLContext *)context);
    CHECK_SURFACE(64, 48);

    CHECK(SDL_GL_MakeCurrent(NULL, NULL));
    CHECK(FakeEGL_GetThread()->context == NULL);
    CHECK(FakeEGL_GetThread()->surface == NULL);

    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* ---- Selection of the device ---- */

static void egl_device_hint(void)
{
    static const char *invalid_devices[] = { "2", "-1", "-1000" };
    SDL_Window *window;
    int i;

    Init();

    for (i = 0; i < FAKE_EGL_DEVICES; ++i) {
        char hint[16];

        SDL_snprintf(hint, sizeof(hint), "%d", i);
        SDL_SetHint("SDL_HINT_EGL_DEVICE", hint);
        window = CreateOpenGLWindow(64, 48, 0);
        CHECK(fakeegl.display_device == &fakeegl.devices[i]);
        SDL_DestroyWindow(window);
    }

    for (i = 0; i < (int)SDL_arraysize(invalid_devices); ++i) {
        printf("device %s\n", invalid_devices[i]);
        SDL_SetHint("SDL_HINT_EGL_DEVICE", invalid_devices[i]);
        window = SDL_CreateWindow("regress_offscreen", 64, 48, SDL_WINDOW_OPENGL);
        CHECK(window == NULL);
        CHECK_STRING(SDL_GetError(), "Invalid EGL device is requested.");
        CHECK_INT(fakeegl.unknown_devices, 0);
        SDL_DestroyWindow(window);
    }

    SDL_Quit();
}

/* ---- Window surfaces ---- */

static void window_surface_without_memory(void)
{
    SDL_Window *window;
    SDL_Surface *surface;
    bool failed;
    int i = 0;

    Init();
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0");
    window = SDL_CreateWindow("regress_offscreen", 64, 48, 0);
    REQUIRE(window != NULL);

    do {
        FailAllocation(i);
        surface = SDL_GetWindowSurface(window);
        failed = RestoreAllocations();
        if (surface && !SDL_UpdateWindowSurface(window)) {
            printf("the surface can't be used after allocation %d failed: %s\n", i, SDL_GetError());
            ++regression_failures;
        }
        CHECK(SDL_DestroyWindowSurface(window));
        ++i;
    } while (failed && i < 100);

    CHECK(!failed);
    CHECK(surface != NULL);
    SDL_DestroyWindow(window);
    SDL_Quit();
}

/* A framebuffer with 10 bits per channel, like the one of an X server with a depth of 30 bits */
static bool CreateFramebuffer10Bit(SDL_VideoDevice *_this, SDL_Window *window, SDL_PixelFormat *format, void **pixels, int *pitch)
{
    static Uint32 framebuffer[64 * 64];

    REQUIRE(window->w == 64 && window->h == 64);
    *format = SDL_PIXELFORMAT_XRGB2101010;
    *pixels = framebuffer;
    *pitch = 64 * sizeof(framebuffer[0]);
    return true;
}

static bool UpdateFramebuffer10Bit(SDL_VideoDevice *_this, SDL_Window *window, const SDL_Rect *rects, int numrects)
{
    return true;
}

/* Checks that an image has the same color as a filled rectangle, except for the rounding from 8 to 10 bits */
static void CheckColors10Bit(SDL_Surface *surface, int image_x, int image_y, int fill_x, int fill_y)
{
    const Uint32 *pixels = (const Uint32 *)surface->pixels;
    const Uint32 image = pixels[image_y * surface->pitch / 4 + image_x];
    const Uint32 fill = pixels[fill_y * surface->pitch / 4 + fill_x];
    int shift;

    for (shift = 0; shift <= 20; shift += 10) {
        if (SDL_abs((int)((image >> shift) & 0x3FF) - (int)((fill >> shift) & 0x3FF)) > 3) {
            printf("the image is %08x, but the rectangle is %08x\n", (unsigned int)image, (unsigned int)fill);
            ++regression_failures;
            break;
        }
    }
}

static void window_surface_10_bits(void)
{
    static const SDL_PixelFormat formats[] = { SDL_PIXELFORMAT_XRGB8888, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB24 };
    const SDL_Rect fill_rect = { 0, 0, 16, 16 };
    const SDL_FRect render_fill_rect = { 0.0f, 0.0f, 16.0f, 16.0f };
    const SDL_FRect render_texture_rect = { 32.0f, 32.0f, 16.0f, 16.0f };
    int i;

    Init();
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0");
    SDL_GetVideoDevice()->CreateWindowFramebuffer = CreateFramebuffer10Bit;
    SDL_GetVideoDevice()->UpdateWindowFramebuffer = UpdateFramebuffer10Bit;
    SDL_GetVideoDevice()->DestroyWindowFramebuffer = NULL;

    for (i = 0; i < (int)SDL_arraysize(formats); ++i) {
        SDL_Window *window;
        SDL_Surface *surface;
        SDL_Surface *image;
        SDL_Renderer *renderer;
        SDL_Texture *texture;
        SDL_Rect blit_rect = { 32, 32, 16, 16 };

        printf("%s\n", SDL_GetPixelFormatName(formats[i]));
        image = SDL_CreateSurface(16, 16, formats[i]);
        SDL_FillSurfaceRect(image, NULL, SDL_MapSurfaceRGB(image, 128, 64, 32));

        window = SDL_CreateWindow("regress_offscreen", 64, 64, 0);
        REQUIRE(window != NULL);
        surface = SDL_GetWindowSurface(window);
        REQUIRE(surface != NULL);
        CHECK_INT(surface->format, SDL_PIXELFORMAT_XRGB2101010);
        SDL_FillSurfaceRect(surface, &fill_rect, SDL_MapSurfaceRGB(surface, 128, 64, 32));
        CHECK(SDL_BlitSurface(image, NULL, surface, &blit_rect));
        CheckColors10Bit(surface, 40, 40, 8, 8);
        SDL_DestroyWindow(window);

        printf("with the software renderer\n");
        window = SDL_CreateWindow("regress_offscreen", 64, 64, 0);
        REQUIRE(window != NULL);
        renderer = SDL_CreateRenderer(window, SDL_SOFTWARE_RENDERER);
        REQUIRE(renderer != NULL);
        texture = SDL_CreateTextureFromSurface(renderer, image);
        REQUIRE(texture != NULL);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        SDL_SetRenderDrawColor(renderer, 128, 64, 32, 255);
        SDL_RenderFillRect(renderer, &render_fill_rect);
        SDL_RenderTexture(renderer, texture, NULL, &render_texture_rect);
        SDL_RenderPresent(renderer);
        surface = SDL_GetWindowSurface(window);
        REQUIRE(surface != NULL);
        CheckColors10Bit(surface, 40, 40, 8, 8);
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_DestroySurface(image);
    }
    SDL_Quit();
}

/* ---- Vulkan ---- */

static void vulkan_extensions_after_unload(void)
{
#ifdef SDL_VIDEO_VULKAN
    Uint32 count = 0;

    fakevulkan.installed = true;
    Init();
    CHECK(SDL_Vulkan_LoadLibrary(NULL));
    CHECK(SDL_Vulkan_GetInstanceExtensions(&count) != NULL);
    CHECK_INT(count, 2);
    SDL_Vulkan_UnloadLibrary();
    CHECK(!fakevulkan.loaded);

    /* The functions of the library can't be called anymore */
    SDL_Vulkan_GetInstanceExtensions(&count);
    CHECK_INT(fakevulkan.calls_after_unload, 0);

    printf("after a failed load\n");
    fakevulkan.missing_surface_extension = true;
    CHECK(!SDL_Vulkan_LoadLibrary(NULL));
    CHECK(!fakevulkan.loaded);
    SDL_Vulkan_GetInstanceExtensions(&count);
    CHECK_INT(fakevulkan.calls_after_unload, 0);

    printf("after another load\n");
    fakevulkan.missing_surface_extension = false;
    CHECK(SDL_Vulkan_LoadLibrary(NULL));
    CHECK(SDL_Vulkan_GetInstanceExtensions(&count) != NULL);
    CHECK_INT(count, 2);
    SDL_Vulkan_UnloadLibrary();
    SDL_Quit();
#else
    SKIP("SDL was built without Vulkan");
#endif
}

static const RegressionCase cases[] = {
    { "failed_attribute_callbacks", failed_attribute_callbacks },
    { "resized_window", resized_window },
    { "fullscreen_window", fullscreen_window },
    { "resize_while_fullscreen", resize_while_fullscreen },
    { "window_resized_on_other_thread", window_resized_on_other_thread },
    { "resize_after_attributes_changed", resize_after_attributes_changed },
    { "failed_resize", failed_resize },
    { "context_without_window", context_without_window },
    { "egl_device_hint", egl_device_hint },
    { "window_surface_without_memory", window_surface_without_memory },
    { "window_surface_10_bits", window_surface_10_bits },
    { "vulkan_extensions_after_unload", vulkan_extensions_after_unload },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
