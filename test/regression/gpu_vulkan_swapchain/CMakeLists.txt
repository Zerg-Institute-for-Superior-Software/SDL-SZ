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
        swapchain_texture_names
        failed_submission
        change_swapchain_with_unfinished_frame
        change_swapchain_after_frame
        change_swapchain_after_lost_device
        acquire_with_unfinished_frame
        acquire_second_texture
        destroy_lost_device
        destroy_lost_device_out_of_memory
        failed_reset
        non_swapchain_submit_cleanup
        wait_timeout_fence_and_swapchain
        present_wait_paces_allowed_frames_in_flight
        low_latency_property_pins_present_wait_and_falls_back
        async_present_thread_unblocks_submit_and_propagates_out_of_date
        async_present_wait_out_of_date_and_clamped_extent
        async_present_transient_submit_error_recovers
        present_wait2_preferred_and_paces_frames
        display_timing_fallback_paces_vsync_frames
        mailbox_respects_max_image_count
)

# SDL_stack_alloc() uses the heap here
add_sdl_regression_test(gpu_vulkan_swapchain/no_alloca
    SOURCES
        regress_gpu_vulkan_swapchain.c
        "${SDL3_SOURCE_DIR}/src/gpu/vulkan/SDL_gpu_vulkan.c"
    DEFINITIONS SDL_DISABLE_ALLOCA
    CASES
        incomplete_swapchain
        out_of_memory_swapchain
)
