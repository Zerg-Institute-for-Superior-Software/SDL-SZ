add_sdl_regression_test(gpu_vulkan_no_alloca
    SOURCES
        regress_gpu_vulkan_no_alloca.c
        "${SDL3_SOURCE_DIR}/src/gpu/vulkan/SDL_gpu_vulkan.c"
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../gpu_vulkan_desc"
    DEFINITIONS SDL_DISABLE_ALLOCA
    CASES
        failed_wait_for_fences
        xr_swapchain_formats
        xr_device_memory
        xr_swapchain_memory
        xr_swapchain_names
        xr_swapchain_failure
        xr_swapchain_commands
)
