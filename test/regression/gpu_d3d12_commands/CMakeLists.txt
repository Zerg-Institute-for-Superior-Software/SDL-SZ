if(NOT WIN32 OR NOT SDL_GPU_D3D12)
    return()
endif()

add_sdl_regression_test(gpu_d3d12_commands
    SOURCES regress_gpu_d3d12_commands.c
    CASES
        compute_pass_with_extra_bindings
        other_thread_after_failed_submission
        other_thread_after_failed_wait
        other_thread_after_failed_wait_for_idle
        wait_for_recycled_fence
        wait_for_idle_with_recycled_fence
        wait_for_many_fences
        too_many_occlusion_queries
        repeated_occlusion_queries
        occlusion_query_without_buffer
        vertex_buffers_with_empty_slots
        copy_compressed_mips_to_buffer
        formats_for_simultaneous_read_write
        resize_window_with_unfinished_frame
        resize_window_with_swapchain_error
        change_swapchain_with_unfinished_frame
        change_swapchain_with_error
        change_frames_in_flight_with_error
        claim_window_without_swapchain_parent
        memory_after_failed_submission
        window_after_failed_submission
        large_uniform_data
        removed_device_fence
        removed_device_descriptors
        removed_device_submission
        removed_device_wait_for_idle
        removed_device_uniform_data
        removed_device_error
        create_device_with_error
        command_buffer_out_of_memory
)
