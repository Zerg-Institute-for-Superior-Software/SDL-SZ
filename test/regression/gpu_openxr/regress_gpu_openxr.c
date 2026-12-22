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

#ifdef HAVE_GPU_OPENXR

static XrInstance xr_instance;
static XrSystemId xr_system;

static SDL_GPUDevice *CreateXRDevice(bool debug_mode)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_GPUDevice *device;

    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, debug_mode);
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
    SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_ENABLE_BOOLEAN, true);
    SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_INSTANCE_POINTER, &xr_instance);
    SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_SYSTEM_ID_POINTER, &xr_system);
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
        CHECK(CreateXRDevice(true) == NULL);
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

    device = CreateXRDevice(true);
    REQUIRE(device != NULL);
    CHECK(FakeLast(VK_OBJECT_TYPE_DEVICE) != NULL);
    SDL_DestroyGPUDevice(device);
    CHECK(fake.objects == NULL);
    CHECK_INT(fake.num_errors, 0);
    SDL_Quit();
}

#else

static void library_without_functions(void)
{
    SKIP("SDL was built without OpenXR");
}

#endif /* HAVE_GPU_OPENXR */

static const RegressionCase cases[] = {
    { "library_without_functions", library_without_functions },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
