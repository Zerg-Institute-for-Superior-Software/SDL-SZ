add_sdl_regression_test(gpu_vulkan_swapchain
    SOURCES regress_gpu_vulkan_swapchain.c
    CASES
        recreation_during_cleanup
        released_fence_in_use
        minimized_window
        failed_swapchain_recreation
        incomplete_swapchain
        out_of_memory_swapchain
        lost_surface
        window_without_surface
        window_claimed_twice
        present_to_many_windows
        out_of_memory_claim
        out_of_memory_acquire
        surface_lost_during_recreation
)
