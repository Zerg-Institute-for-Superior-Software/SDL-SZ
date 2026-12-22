/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* Loading and starting OpenXR for a GPU device, on top of the fake Vulkan driver */
#include "SDL_internal.h"

#include "regression.h"

#include "fake_openxr.h"
#include "fake_vulkan.h"

#include "../../testautomation_memory.h"

#ifdef HAVE_GPU_OPENXR

static XrInstance xr_instance;
static XrSystemId xr_system;

static SDL_GPUDevice *CreateXRDevice(bool debug_mode, const char *extra_layer)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_GPUDevice *device;

    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, debug_mode);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_ENABLE_BOOLEAN, true);
    SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_INSTANCE_POINTER, &xr_instance);
    SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_SYSTEM_ID_POINTER, &xr_system);
    if (extra_layer) {
        SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_LAYER_NAMES_POINTER, (void *)&extra_layer);
        SDL_SetNumberProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_LAYER_COUNT_NUMBER, 1);
    }
    device = SDL_CreateGPUDeviceWithProperties(props);
    SDL_DestroyProperties(props);
    return device;
}

/* SDL_HINT_OPENXR_LIBRARY can name any library, for example one that isn't an OpenXR loader */
static void library_without_functions(void)
{
    static const char *functions[] = {
        "xrGetInstanceProcAddr",
        "xrEnumerateApiLayerProperties",
        "xrCreateInstance",
        "xrEnumerateInstanceExtensionProperties"
    };
    SDL_GPUDevice *device;
    int i;

    FakeVulkan_Init();

    for (i = 0; i < SDL_arraysize(functions); ++i) {
        fake_xr.missing_function = functions[i];
        SDL_ClearError();
        CHECK(!SDL_OpenXR_LoadLibrary());
        CHECK(SDL_strstr(SDL_GetError(), functions[i]) != NULL);
        CHECK_INT(fake_xr.libraries_loaded, 0);
        CHECK(SDL_OpenXR_GetXrGetInstanceProcAddr() == NULL);
        CHECK(CreateXRDevice(true, NULL) == NULL);
        CHECK_INT(fake_xr.libraries_loaded, 0);
    }

    /* A complete library can still be loaded, and has to be unloaded as often as it was loaded */
    fake_xr.missing_function = NULL;
    CHECK(SDL_OpenXR_LoadLibrary());
    CHECK(SDL_OpenXR_LoadLibrary());
    CHECK_INT(fake_xr.libraries_loaded, 1);
    CHECK(SDL_OpenXR_GetXrGetInstanceProcAddr() == fake_xrGetInstanceProcAddr);
    SDL_OpenXR_UnloadLibrary();
    CHECK_INT(fake_xr.libraries_loaded, 1);
    SDL_OpenXR_UnloadLibrary();
    CHECK_INT(fake_xr.libraries_loaded, 0);
    CHECK(SDL_OpenXR_GetXrGetInstanceProcAddr() == NULL);

    device = CreateXRDevice(true, NULL);
    REQUIRE(device != NULL);
    CHECK(FakeLast(VK_OBJECT_TYPE_DEVICE) != NULL);
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

#define VALIDATION_LAYER "XR_APILAYER_LUNARG_core_validation"
#define OTHER_LAYER      "XR_APILAYER_TEST_other"

/* Creates a device and checks which API layers it enables */
static void CheckLayers(bool debug_mode, const char *extra_layer, const char *first, const char *second)
{
    SDL_GPUDevice *device = CreateXRDevice(debug_mode, extra_layer);

    REQUIRE(device != NULL);
    SDL_DestroyGPUDevice(device);
    CHECK_INT(fake_xr.num_enabled_layers, (first ? 1 : 0) + (second ? 1 : 0));
    CHECK(!first || SDL_strcmp(fake_xr.enabled_layers[0], first) == 0);
    CHECK(!second || SDL_strcmp(fake_xr.enabled_layers[1], second) == 0);
}

/* The validation layer is enabled in debug mode if it's installed */
static void validation_layer(void)
{
    FakeVulkan_Init();

    CheckLayers(true, NULL, NULL, NULL);

    fake_xr.layers[fake_xr.num_layers++] = OTHER_LAYER;
    CheckLayers(true, NULL, NULL, NULL);
    CheckLayers(true, OTHER_LAYER, OTHER_LAYER, NULL);

    fake_xr.layers[fake_xr.num_layers++] = VALIDATION_LAYER;
    CheckLayers(true, NULL, VALIDATION_LAYER, NULL);
    CheckLayers(true, OTHER_LAYER, OTHER_LAYER, VALIDATION_LAYER);
    CheckLayers(false, NULL, NULL, NULL);
    CheckLayers(false, OTHER_LAYER, OTHER_LAYER, NULL);

    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

static void instance_functions_without_memory(void)
{
    const XrInstance instance = (XrInstance)(uintptr_t)&fake_xr;
    XrInstancePfns *functions;

    CHECK(SDL_OpenXR_LoadLibrary());

    FailAllocation(0);
    functions = SDL_OPENXR_LoadInstanceSymbols(instance);
    CHECK(RestoreAllocations());
    CHECK(functions == NULL);

    functions = SDL_OPENXR_LoadInstanceSymbols(instance);
    REQUIRE(functions != NULL);
    CHECK(functions->xrDestroyInstance == fake_xrDestroyInstance);
    SDL_free(functions);

    SDL_OpenXR_UnloadLibrary();
    CHECK_INT(fake_xr.libraries_loaded, 0);
}

#else

static void library_without_functions(void)
{
    SKIP("SDL was built without OpenXR");
}

static void validation_layer(void)
{
    SKIP("SDL was built without OpenXR");
}

static void instance_functions_without_memory(void)
{
    SKIP("SDL was built without OpenXR");
}

#endif /* HAVE_GPU_OPENXR */

static const RegressionCase cases[] = {
    { "library_without_functions", library_without_functions },
    { "validation_layer", validation_layer },
    { "instance_functions_without_memory", instance_functions_without_memory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
