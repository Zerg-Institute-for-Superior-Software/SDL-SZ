if(NOT WIN32 OR NOT SDL_GPU_D3D12)
    return()
endif()

add_sdl_regression_test(gpu_d3d12_device
    SOURCES regress_gpu_d3d12_device.c
    CASES
        pipeline_with_all_bindings
        fence_released_early
        fence_of_failed_submission
)
