if(NOT WIN32 OR NOT SDL_GPU_D3D12)
    return()
endif()

add_sdl_regression_test(gpu_d3d12_commands
    SOURCES regress_gpu_d3d12_commands.c
    CASES
        compute_pass_with_extra_bindings
        render_pass_3d_texture_slices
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
        window_after_cancelled_frame
        acquire_second_texture
        large_uniform_data
        removed_device_fence
        removed_device_descriptors
        removed_device_submission
        removed_device_wait_for_idle
        removed_device_uniform_data
        removed_device_error
        create_device_with_error
        create_device_out_of_memory
        command_buffer_out_of_memory
        texture_out_of_memory
        no_descriptors
        released_resources_without_memory
        cycled_resources_without_memory
        uniform_buffers_without_memory
        descriptor_heaps_without_memory
        releasing_without_memory
        releasing_fences_without_memory
        cycling_out_of_memory
        texture_downloads_out_of_memory
        texture_uploads_out_of_memory
        descriptors_out_of_memory
        recording_out_of_memory
        submission_out_of_memory
        claim_window_out_of_memory
        names_out_of_memory
)

# Microsoft's d3d10warp.dll has an internal use-after-free when ID3D12Device5::RemoveDevice()
# aborts a queued CopyBufferRegion and the resources are released immediately, which crashes
# inside d3d10warp.dll when sdlprocdump activates the Windows NT Debug Heap (0xFEEEFEEE).
# SDL's own allocations are still checked by CheckFreedMemory() inside this test.
set_property(TEST "regression/gpu_d3d12_commands/removed_device_wait_for_idle" APPEND PROPERTY
    ENVIRONMENT "_NO_DEBUG_HEAP=1"
)
