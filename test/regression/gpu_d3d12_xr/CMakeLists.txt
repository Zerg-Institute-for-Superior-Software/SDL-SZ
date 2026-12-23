if(NOT WIN32 OR NOT SDL_GPU_D3D12)
    return()
endif()

add_sdl_regression_test(gpu_d3d12_xr
    SOURCES regress_gpu_d3d12_xr.c
    DEFINITIONS SDL_DISABLE_ALLOCA
    CASES
        swapchain_formats
        swapchain_memory
        swapchain_failure
        device_memory
        create_device_with_error
)
