add_sdl_regression_test(gpu_vulkan_swapchain
    SOURCES regress_gpu_vulkan_swapchain.c
    CASES
        recreation_during_cleanup
)
