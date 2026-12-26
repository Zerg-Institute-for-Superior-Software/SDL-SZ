/*
 * Regression tests for Android, macOS (Cocoa), and iOS/tvOS (UIKit) WebGPU
 * surface creation backends (PR #185 / Issue #93).
 */

#include "SDL_internal.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_wgpu.h>

/* Pull in all three Dawn surface backends with mocked Dawn + Apple MetalView hooks.
 * Namespace internal/mocked symbols so linking against SDL3-static on macOS/iOS/Dawn
 * never produces duplicate symbol collisions. */
#ifndef SDL_VIDEO_WEBGPU
#define SDL_VIDEO_WEBGPU 1
#endif
#ifndef SDL_VIDEO_DRIVER_ANDROID
#define SDL_VIDEO_DRIVER_ANDROID 1
#endif
#ifndef SDL_VIDEO_DRIVER_COCOA
#define SDL_VIDEO_DRIVER_COCOA 1
#endif
#ifndef SDL_VIDEO_DRIVER_UIKIT
#define SDL_VIDEO_DRIVER_UIKIT 1
#endif

#define Android_WGPU_CreateSurface  Test_Android_WGPU_CreateSurface
#define Android_WGPU_DestroySurface Test_Android_WGPU_DestroySurface
#define Cocoa_WGPU_CreateSurface    Test_Cocoa_WGPU_CreateSurface
#define Cocoa_WGPU_DestroySurface   Test_Cocoa_WGPU_DestroySurface
#define UIKit_WGPU_CreateSurface    Test_UIKit_WGPU_CreateSurface
#define UIKit_WGPU_DestroySurface   Test_UIKit_WGPU_DestroySurface
#define Cocoa_Metal_CreateView      Test_Cocoa_Metal_CreateView
#define Cocoa_Metal_DestroyView     Test_Cocoa_Metal_DestroyView
#define Cocoa_Metal_GetLayer        Test_Cocoa_Metal_GetLayer
#define UIKit_Metal_CreateView      Test_UIKit_Metal_CreateView
#define UIKit_Metal_DestroyView     Test_UIKit_Metal_DestroyView
#define UIKit_Metal_GetLayer        Test_UIKit_Metal_GetLayer
#define wgpuInstanceCreateSurface   Test_wgpuInstanceCreateSurface
#define wgpuSurfaceRelease          Test_wgpuSurfaceRelease

#include "video/android/SDL_androidwgpu_dawn.cpp"
#include "video/cocoa/SDL_cocoawgpu_dawn.cpp"
#include "video/uikit/SDL_uikitwgpu_dawn.cpp"

/* SDL_internal.h pulls SDL_main.h which renames main() on Windows. */
#undef main

#define ASSERT_TRUE(cond)                                                          \
    do {                                                                           \
        if (!(cond)) {                                                             \
            SDL_LogError(SDL_LOG_CATEGORY_TEST, "FAIL %s:%d: %s (err=%s)",         \
                         __FILE__, __LINE__, #cond, SDL_GetError());               \
            return 1;                                                              \
        }                                                                          \
    } while (0)

/* Mock Dawn state */
static WGPUInstance g_last_instance = NULL;
static WGPUSType g_last_stype = (WGPUSType)0;
static void *g_last_native_ptr = NULL;
static size_t g_last_label_len = 0;
static bool g_fail_create_surface = false;
static WGPUSurface g_fake_surface = (WGPUSurface)(uintptr_t)0x50AF0001u;
static int g_release_calls = 0;
static WGPUSurface g_last_released_surface = NULL;

/* Mock MetalView / CFRelease state */
static int g_cocoa_create_calls = 0;
static int g_cocoa_destroy_calls = 0;
static int g_uikit_create_calls = 0;
static int g_uikit_destroy_calls = 0;
static int g_cf_release_calls = 0;
static const void *g_last_cf_released = NULL;
static bool g_fail_metal_create = false;
static bool g_null_metal_layer = false;
static void *g_fake_cocoa_view = (void *)(uintptr_t)0xC0C0A001u;
static void *g_fake_cocoa_layer = (void *)(uintptr_t)0xC0C0A002u;
static void *g_fake_uikit_view = (void *)(uintptr_t)0x01F00001u;
static void *g_fake_uikit_layer = (void *)(uintptr_t)0x01F00002u;

static void reset_mocks(void)
{
    g_last_instance = NULL;
    g_last_stype = (WGPUSType)0;
    g_last_native_ptr = NULL;
    g_last_label_len = 0;
    g_fail_create_surface = false;
    g_release_calls = 0;
    g_last_released_surface = NULL;
    g_cocoa_create_calls = 0;
    g_cocoa_destroy_calls = 0;
    g_uikit_create_calls = 0;
    g_uikit_destroy_calls = 0;
    g_cf_release_calls = 0;
    g_last_cf_released = NULL;
    g_fail_metal_create = false;
    g_null_metal_layer = false;
}

extern "C" {

WGPUSurface wgpuInstanceCreateSurface(WGPUInstance instance, WGPUSurfaceDescriptor const *descriptor)
{
    g_last_instance = instance;
    g_last_stype = (WGPUSType)0;
    g_last_native_ptr = NULL;
    g_last_label_len = descriptor ? descriptor->label.length : 0;

    if (descriptor && descriptor->nextInChain) {
        g_last_stype = descriptor->nextInChain->sType;
        if (g_last_stype == WGPUSType_SurfaceSourceAndroidNativeWindow) {
            const WGPUSurfaceSourceAndroidNativeWindow *src =
                (const WGPUSurfaceSourceAndroidNativeWindow *)descriptor->nextInChain;
            g_last_native_ptr = src->window;
        } else if (g_last_stype == WGPUSType_SurfaceSourceMetalLayer) {
            const WGPUSurfaceSourceMetalLayer *src =
                (const WGPUSurfaceSourceMetalLayer *)descriptor->nextInChain;
            g_last_native_ptr = src->layer;
        }
    }

    return g_fail_create_surface ? NULL : g_fake_surface;
}

void wgpuSurfaceRelease(WGPUSurface surface)
{
    ++g_release_calls;
    g_last_released_surface = surface;
}

void SDL_TestFake_CFRelease(const void *cf)
{
    ++g_cf_release_calls;
    g_last_cf_released = cf;
}

SDL_MetalView Cocoa_Metal_CreateView(SDL_VideoDevice *_this, SDL_Window *window)
{
    (void)_this;
    (void)window;
    ++g_cocoa_create_calls;
    if (g_fail_metal_create) {
        SDL_SetError("mock cocoa metal view failure");
        return NULL;
    }
    return (SDL_MetalView)g_fake_cocoa_view;
}

void Cocoa_Metal_DestroyView(SDL_VideoDevice *_this, SDL_MetalView view)
{
    (void)_this;
    (void)view;
    ++g_cocoa_destroy_calls;
}

void *Cocoa_Metal_GetLayer(SDL_VideoDevice *_this, SDL_MetalView view)
{
    (void)_this;
    if (view != (SDL_MetalView)g_fake_cocoa_view || g_null_metal_layer) {
        return NULL;
    }
    return g_fake_cocoa_layer;
}

SDL_MetalView UIKit_Metal_CreateView(SDL_VideoDevice *_this, SDL_Window *window)
{
    (void)_this;
    (void)window;
    ++g_uikit_create_calls;
    if (g_fail_metal_create) {
        SDL_SetError("mock uikit metal view failure");
        return NULL;
    }
    return (SDL_MetalView)g_fake_uikit_view;
}

void UIKit_Metal_DestroyView(SDL_VideoDevice *_this, SDL_MetalView view)
{
    (void)_this;
    (void)view;
    ++g_uikit_destroy_calls;
}

void *UIKit_Metal_GetLayer(SDL_VideoDevice *_this, SDL_MetalView view)
{
    (void)_this;
    if (view != (SDL_MetalView)g_fake_uikit_view || g_null_metal_layer) {
        return NULL;
    }
    return g_fake_uikit_layer;
}

} // extern "C"

static int test_public_api_validation(void)
{
    /* Verify ABI sType constants and struct layout for Android & Metal sources. */
    ASSERT_TRUE(WGPUSType_SurfaceSourceMetalLayer == 0x00000004);
    ASSERT_TRUE(WGPUSType_SurfaceSourceAndroidNativeWindow == 0x00000008);
    ASSERT_TRUE(offsetof(WGPUSurfaceSourceMetalLayer, chain) == 0);
    ASSERT_TRUE(offsetof(WGPUSurfaceSourceAndroidNativeWindow, chain) == 0);

    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO));

    SDL_Window *win = SDL_CreateWindow("WgpuDummy", 128, 128, SDL_WINDOW_HIDDEN);
    ASSERT_TRUE(win != NULL);

    WGPUInstance dummy_inst = (WGPUInstance)(uintptr_t)0x1234u;
    WGPUSurface surf = NULL;
    ASSERT_TRUE(!SDL_WGPU_CreateSurface(NULL, dummy_inst, &surf));
    ASSERT_TRUE(!SDL_WGPU_CreateSurface(win, NULL, &surf));
    ASSERT_TRUE(!SDL_WGPU_CreateSurface(win, dummy_inst, NULL));
    ASSERT_TRUE(!SDL_WGPU_CreateSurface(win, dummy_inst, &surf));
    SDL_WGPU_DestroySurface(NULL);

    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

static int test_android_backend_surface(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO));

    SDL_Window *win = SDL_CreateWindow("WgpuAndroid", 128, 128, SDL_WINDOW_HIDDEN);
    ASSERT_TRUE(win != NULL);

    WGPUInstance inst = (WGPUInstance)(uintptr_t)0xA1D01D00u;
    WGPUSurface surf = (WGPUSurface)(uintptr_t)0xDEADu;

    /* Missing ANativeWindow property must fail cleanly without invoking Dawn. */
    reset_mocks();
    ASSERT_TRUE(!Android_WGPU_CreateSurface(NULL, win, inst, &surf));
    ASSERT_TRUE(surf == NULL);
    ASSERT_TRUE(g_last_instance == NULL);

    /* NULL parameter validation. */
    ASSERT_TRUE(!Android_WGPU_CreateSurface(NULL, NULL, inst, &surf));
    ASSERT_TRUE(!Android_WGPU_CreateSurface(NULL, win, NULL, &surf));
    ASSERT_TRUE(!Android_WGPU_CreateSurface(NULL, win, inst, NULL));

    /* Set fake ANativeWindow pointer and verify success path. */
    void *fake_anw = (void *)(uintptr_t)0xA1D01D99u;
    ASSERT_TRUE(SDL_SetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, fake_anw));

    reset_mocks();
    ASSERT_TRUE(Android_WGPU_CreateSurface(NULL, win, inst, &surf));
    ASSERT_TRUE(surf == g_fake_surface);
    ASSERT_TRUE(g_last_instance == inst);
    ASSERT_TRUE(g_last_stype == WGPUSType_SurfaceSourceAndroidNativeWindow);
    ASSERT_TRUE(g_last_native_ptr == fake_anw);
    ASSERT_TRUE(g_last_label_len == WGPU_STRLEN);

    /* Dawn returning NULL must fail cleanly. */
    reset_mocks();
    g_fail_create_surface = true;
    ASSERT_TRUE(!Android_WGPU_CreateSurface(NULL, win, inst, &surf));
    ASSERT_TRUE(surf == NULL);

    /* DestroySurface NULL guard + valid release. */
    reset_mocks();
    Android_WGPU_DestroySurface(NULL);
    ASSERT_TRUE(g_release_calls == 0);
    Android_WGPU_DestroySurface(g_fake_surface);
    ASSERT_TRUE(g_release_calls == 1);
    ASSERT_TRUE(g_last_released_surface == g_fake_surface);

    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

static int test_cocoa_backend_surface(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO));

    SDL_Window *win = SDL_CreateWindow("WgpuCocoa", 128, 128, SDL_WINDOW_HIDDEN);
    ASSERT_TRUE(win != NULL);
    SDL_VideoDevice *dev = (SDL_VideoDevice *)(uintptr_t)0xD3000001u;
    WGPUInstance inst = (WGPUInstance)(uintptr_t)0xC0C0A111u;
    WGPUSurface surf = NULL;

    /* NULL _this reports '_this', not 'surface' */
    SDL_ClearError();
    ASSERT_TRUE(!Cocoa_WGPU_CreateSurface(NULL, win, inst, &surf));
    ASSERT_TRUE(SDL_strstr(SDL_GetError(), "_this") != NULL);

    /* CreateView failure */
    reset_mocks();
    g_fail_metal_create = true;
    ASSERT_TRUE(!Cocoa_WGPU_CreateSurface(dev, win, inst, &surf));
    ASSERT_TRUE(g_cocoa_create_calls == 1 && g_cocoa_destroy_calls == 0 && g_cf_release_calls == 0);

    /* NULL CAMetalLayer cleans up view without leaking */
    reset_mocks();
    g_null_metal_layer = true;
    ASSERT_TRUE(!Cocoa_WGPU_CreateSurface(dev, win, inst, &surf));
    ASSERT_TRUE(g_cocoa_create_calls == 1 && g_cocoa_destroy_calls == 1 && g_cf_release_calls == 0);

    /* Dawn surface failure cleans up view without leaking */
    reset_mocks();
    g_fail_create_surface = true;
    ASSERT_TRUE(!Cocoa_WGPU_CreateSurface(dev, win, inst, &surf));
    ASSERT_TRUE(g_cocoa_create_calls == 1 && g_cocoa_destroy_calls == 1 && g_cf_release_calls == 0);

    /* Happy path forwards CAMetalLayer and drops extra CFBridgingRetain ref */
    reset_mocks();
    ASSERT_TRUE(Cocoa_WGPU_CreateSurface(dev, win, inst, &surf));
    ASSERT_TRUE(surf == g_fake_surface);
    ASSERT_TRUE(g_last_instance == inst);
    ASSERT_TRUE(g_last_stype == WGPUSType_SurfaceSourceMetalLayer);
    ASSERT_TRUE(g_last_native_ptr == g_fake_cocoa_layer);
    ASSERT_TRUE(g_cocoa_create_calls == 1 && g_cocoa_destroy_calls == 0);
    ASSERT_TRUE(g_cf_release_calls == 1 && g_last_cf_released == g_fake_cocoa_view);

    /* NULL-safe destroy */
    reset_mocks();
    Cocoa_WGPU_DestroySurface(NULL);
    ASSERT_TRUE(g_release_calls == 0);
    Cocoa_WGPU_DestroySurface(g_fake_surface);
    ASSERT_TRUE(g_release_calls == 1 && g_last_released_surface == g_fake_surface);

    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

static int test_uikit_backend_surface(void)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO));

    SDL_Window *win = SDL_CreateWindow("WgpuUIKit", 128, 128, SDL_WINDOW_HIDDEN);
    ASSERT_TRUE(win != NULL);
    SDL_VideoDevice *dev = (SDL_VideoDevice *)(uintptr_t)0xD3000002u;
    WGPUInstance inst = (WGPUInstance)(uintptr_t)0x01F01111u;
    WGPUSurface surf = NULL;

    /* NULL _this reports '_this', not 'surface' */
    SDL_ClearError();
    ASSERT_TRUE(!UIKit_WGPU_CreateSurface(NULL, win, inst, &surf));
    ASSERT_TRUE(SDL_strstr(SDL_GetError(), "_this") != NULL);

    /* CreateView failure */
    reset_mocks();
    g_fail_metal_create = true;
    ASSERT_TRUE(!UIKit_WGPU_CreateSurface(dev, win, inst, &surf));
    ASSERT_TRUE(g_uikit_create_calls == 1 && g_uikit_destroy_calls == 0 && g_cf_release_calls == 0);

    /* NULL CAMetalLayer cleans up view without leaking */
    reset_mocks();
    g_null_metal_layer = true;
    ASSERT_TRUE(!UIKit_WGPU_CreateSurface(dev, win, inst, &surf));
    ASSERT_TRUE(g_uikit_create_calls == 1 && g_uikit_destroy_calls == 1 && g_cf_release_calls == 0);

    /* Dawn surface failure cleans up view without leaking */
    reset_mocks();
    g_fail_create_surface = true;
    ASSERT_TRUE(!UIKit_WGPU_CreateSurface(dev, win, inst, &surf));
    ASSERT_TRUE(g_uikit_create_calls == 1 && g_uikit_destroy_calls == 1 && g_cf_release_calls == 0);

    /* Happy path forwards CAMetalLayer and drops extra CFBridgingRetain ref */
    reset_mocks();
    ASSERT_TRUE(UIKit_WGPU_CreateSurface(dev, win, inst, &surf));
    ASSERT_TRUE(surf == g_fake_surface);
    ASSERT_TRUE(g_last_instance == inst);
    ASSERT_TRUE(g_last_stype == WGPUSType_SurfaceSourceMetalLayer);
    ASSERT_TRUE(g_last_native_ptr == g_fake_uikit_layer);
    ASSERT_TRUE(g_uikit_create_calls == 1 && g_uikit_destroy_calls == 0);
    ASSERT_TRUE(g_cf_release_calls == 1 && g_last_cf_released == g_fake_uikit_view);

    /* NULL-safe destroy */
    reset_mocks();
    UIKit_WGPU_DestroySurface(NULL);
    ASSERT_TRUE(g_release_calls == 0);
    UIKit_WGPU_DestroySurface(g_fake_surface);
    ASSERT_TRUE(g_release_calls == 1 && g_last_released_surface == g_fake_surface);

    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        SDL_LogError(SDL_LOG_CATEGORY_TEST, "Usage: %s <case>", argv[0]);
        return 1;
    }

    if (SDL_strcmp(argv[1], "public_api_validation") == 0) {
        return test_public_api_validation();
    }
    if (SDL_strcmp(argv[1], "android_backend_surface") == 0) {
        return test_android_backend_surface();
    }
    if (SDL_strcmp(argv[1], "cocoa_backend_surface") == 0) {
        return test_cocoa_backend_surface();
    }
    if (SDL_strcmp(argv[1], "uikit_backend_surface") == 0) {
        return test_uikit_backend_surface();
    }

    SDL_LogError(SDL_LOG_CATEGORY_TEST, "Unknown test case: %s", argv[1]);
    return 1;
}
