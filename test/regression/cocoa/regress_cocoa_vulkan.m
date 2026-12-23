/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Vulkan loader on macOS */

#include "SDL_internal.h"

#include <dlfcn.h>
#include <limits.h>

#define SDL_PLATFORM_MACOS      1
#define SDL_VIDEO_DRIVER_COCOA  1
#undef SDL_VIDEO_DRIVER_WAYLAND
#undef SDL_VIDEO_DRIVER_X11

/* Apple's value, it's NULL on Linux */
#undef RTLD_DEFAULT
#define RTLD_DEFAULT ((void *)-2)

#undef SDL_LoadObject
#undef SDL_LoadFunction
#undef SDL_UnloadObject
#define dlsym             Fake_dlsym
#define SDL_LoadObject    Fake_LoadObject
#define SDL_LoadFunction  Fake_LoadFunction
#define SDL_UnloadObject  Fake_UnloadObject

static void *Fake_dlsym(void *handle, const char *name);
static SDL_SharedObject *Fake_LoadObject(const char *path);
static SDL_FunctionPointer Fake_LoadFunction(SDL_SharedObject *handle, const char *name);
static void Fake_UnloadObject(SDL_SharedObject *handle);

/* From mach-o/dyld.h. There are no libraries next to this application. */
static int _NSGetExecutablePath(char *path, uint32_t *size)
{
    SDL_strlcpy(path, "/nowhere/application", *size);
    return 0;
}

#include <Cocoa/Cocoa.h>

@interface CAMetalLayer : CALayer
+ (CALayer *)layer;
@end

@implementation CAMetalLayer

+ (CALayer *)layer
{
    return nil;
}

@end

#include "../../../src/video/cocoa/SDL_cocoavulkan.m"

#include "../regression.h"

SDL_MetalView Cocoa_Metal_CreateView(SDL_VideoDevice *_this, SDL_Window *window)
{
    return NULL;
}

void Cocoa_Metal_DestroyView(SDL_VideoDevice *_this, SDL_MetalView view)
{
}

void *Cocoa_Metal_GetLayer(SDL_VideoDevice *_this, SDL_MetalView view)
{
    return NULL;
}

/* The libraries that exist */
static const char *library_path; /* A file that can be loaded */
static bool library_has_vulkan;  /* Whether vkGetInstanceProcAddr is in it */
static const char *second_path;  /* Another one, it always has vkGetInstanceProcAddr */
static bool vulkan_is_linked;    /* Whether vkGetInstanceProcAddr is in the application */

static int library; /* Its address is the handle of the library */
static int second_library;
static int num_loads;
static int num_unloads;

static VkResult VKAPI_CALL Fake_vkEnumerateInstanceExtensionProperties(const char *layer, uint32_t *count, VkExtensionProperties *properties)
{
    static const char *const extensions[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_METAL_SURFACE_EXTENSION_NAME };

    if (properties) {
        uint32_t i;

        for (i = 0; i < *count; ++i) {
            SDL_zero(properties[i]);
            SDL_strlcpy(properties[i].extensionName, extensions[i], sizeof(properties[i].extensionName));
        }
    } else {
        *count = SDL_arraysize(extensions);
    }
    return VK_SUCCESS;
}

static PFN_vkVoidFunction VKAPI_CALL Fake_vkGetInstanceProcAddr(VkInstance instance, const char *name)
{
    if (SDL_strcmp(name, "vkEnumerateInstanceExtensionProperties") == 0) {
        return (PFN_vkVoidFunction)Fake_vkEnumerateInstanceExtensionProperties;
    }
    return NULL;
}

static void *Fake_dlsym(void *handle, const char *name)
{
    CHECK(handle == RTLD_DEFAULT);
    CHECK(SDL_strcmp(name, "vkGetInstanceProcAddr") == 0);
    return vulkan_is_linked ? (void *)Fake_vkGetInstanceProcAddr : NULL;
}

static SDL_SharedObject *Fake_LoadObject(const char *path)
{
    if (library_path && SDL_strcmp(path, library_path) == 0) {
        ++num_loads;
        return (SDL_SharedObject *)&library;
    }
    if (second_path && SDL_strcmp(path, second_path) == 0) {
        ++num_loads;
        return (SDL_SharedObject *)&second_library;
    }
    SDL_SetError("%s doesn't exist", path);
    return NULL;
}

static SDL_FunctionPointer Fake_LoadFunction(SDL_SharedObject *handle, const char *name)
{
    CHECK(handle == (SDL_SharedObject *)&library || handle == (SDL_SharedObject *)&second_library);
    CHECK(SDL_strcmp(name, "vkGetInstanceProcAddr") == 0);
    if (handle == (SDL_SharedObject *)&library && !library_has_vulkan) {
        SDL_SetError("%s doesn't exist", name);
        return NULL;
    }
    return (SDL_FunctionPointer)Fake_vkGetInstanceProcAddr;
}

static void Fake_UnloadObject(SDL_SharedObject *handle)
{
    CHECK(handle == (SDL_SharedObject *)&library || handle == (SDL_SharedObject *)&second_library);
    ++num_unloads;
}

static void setup(SDL_VideoDevice *device)
{
    SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), SDL_HINT_VULKAN_LIBRARY);
    SDL_zerop(device);
    library_path = "libvulkan.1.dylib";
    library_has_vulkan = true;
    second_path = NULL;
    vulkan_is_linked = false;
    num_loads = 0;
    num_unloads = 0;
}

/* A path, a library that is linked to the application, and one that is found by its name */
static void test_library_paths(void)
{
    SDL_VideoDevice device;

    setup(&device);
    library_path = "other.dylib";
    CHECK(Cocoa_Vulkan_LoadLibrary(&device, "other.dylib"));
    CHECK(device.vulkan_config.loader_handle == (SDL_SharedObject *)&library);
    CHECK(SDL_strcmp(device.vulkan_config.loader_path, "other.dylib") == 0);
    Cocoa_Vulkan_UnloadLibrary(&device);
    CHECK_INT(num_loads, 1);
    CHECK_INT(num_unloads, 1);

    setup(&device);
    vulkan_is_linked = true;
    CHECK(Cocoa_Vulkan_LoadLibrary(&device, NULL));
    CHECK(device.vulkan_config.loader_handle == RTLD_DEFAULT);
    Cocoa_Vulkan_UnloadLibrary(&device);
    CHECK_INT(num_loads, 0);
    CHECK_INT(num_unloads, 0);

    setup(&device);
    CHECK(Cocoa_Vulkan_LoadLibrary(&device, NULL));
    CHECK(device.vulkan_config.loader_handle == (SDL_SharedObject *)&library);
    CHECK(SDL_strcmp(device.vulkan_config.loader_path, "libvulkan.1.dylib") == 0);
    CHECK(device.vulkan_config.vkGetInstanceProcAddr == (void *)Fake_vkGetInstanceProcAddr);
    Cocoa_Vulkan_UnloadLibrary(&device);
    CHECK_INT(num_loads, 1);
    CHECK_INT(num_unloads, 1);

    setup(&device);
    library_path = NULL;
    CHECK(!Cocoa_Vulkan_LoadLibrary(&device, NULL));
    CHECK(device.vulkan_config.loader_handle == NULL);
}

/* Without a path, the names of the frameworks and libraries are tried in this order. */
static void test_default_names(void)
{
    static const char *const names[] = {
        "vulkan.framework/vulkan",
        "libvulkan.1.dylib",
        "libvulkan.dylib",
        "MoltenVK.framework/MoltenVK",
        "libMoltenVK.dylib"
    };
    SDL_VideoDevice device;
    int i;

    for (i = 0; i < SDL_arraysize(names); ++i) {
        /* It's the only one */
        setup(&device);
        library_path = names[i];
        CHECK(Cocoa_Vulkan_LoadLibrary(&device, NULL));
        CHECK(device.vulkan_config.loader_handle == (SDL_SharedObject *)&library);
        CHECK(SDL_strcmp(device.vulkan_config.loader_path, names[i]) == 0);
        CHECK_INT(num_loads, 1);

        if (i + 1 < SDL_arraysize(names)) {
            /* There is another one after it */
            setup(&device);
            library_path = names[i];
            second_path = names[i + 1];
            CHECK(Cocoa_Vulkan_LoadLibrary(&device, NULL));
            CHECK(device.vulkan_config.loader_handle == (SDL_SharedObject *)&library);
            CHECK_INT(num_loads, 1);
            CHECK_INT(num_unloads, 0);

            /* The first one isn't a Vulkan loader */
            setup(&device);
            library_path = names[i];
            library_has_vulkan = false;
            second_path = names[SDL_arraysize(names) - 1];
            CHECK(Cocoa_Vulkan_LoadLibrary(&device, NULL));
            CHECK(device.vulkan_config.loader_handle == (SDL_SharedObject *)&second_library);
            CHECK(SDL_strcmp(device.vulkan_config.loader_path, second_path) == 0);
            CHECK(device.vulkan_config.vkGetInstanceProcAddr == (void *)Fake_vkGetInstanceProcAddr);
            CHECK_INT(num_loads, 2);
            CHECK_INT(num_unloads, 1);
            Cocoa_Vulkan_UnloadLibrary(&device);
            CHECK_INT(num_unloads, 2);
        }

        /* It isn't a Vulkan loader, and there is no other */
        setup(&device);
        library_path = names[i];
        library_has_vulkan = false;
        CHECK(!Cocoa_Vulkan_LoadLibrary(&device, NULL));
        CHECK(SDL_strstr(SDL_GetError(), "vkGetInstanceProcAddr") != NULL);
        CHECK(SDL_strstr(SDL_GetError(), names[i]) != NULL);
        CHECK(device.vulkan_config.loader_handle == NULL);
        CHECK_INT(num_loads, 1);
        CHECK_INT(num_unloads, 1);
    }

    /* The names aren't used if there is a path or a hint */
    setup(&device);
    CHECK(!Cocoa_Vulkan_LoadLibrary(&device, "other.dylib"));
    CHECK(SDL_SetHint(SDL_HINT_VULKAN_LIBRARY, "other.dylib"));
    CHECK(!Cocoa_Vulkan_LoadLibrary(&device, NULL));
    CHECK(SDL_ResetHint(SDL_HINT_VULKAN_LIBRARY));
    CHECK(device.vulkan_config.loader_handle == NULL);
    CHECK_INT(num_loads, 0);
}

extern const char *GetApplicationPath(void);

/* See uikit_vulkan_application.c */
static void test_application_symbol(void)
{
    CHECK(SDL_strcmp(GetApplicationPath(), "application") == 0);
}

static const RegressionCase cases[] = {
    { "library_paths", test_library_paths },
    { "default_names", test_default_names },
    { "application_symbol", test_application_symbol },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return RunRegressionCases(argc, argv, cases);
    }
}
