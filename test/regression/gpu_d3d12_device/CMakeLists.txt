if(NOT WIN32 OR NOT SDL_GPU_D3D12)
    return()
endif()

add_sdl_regression_test(gpu_d3d12_device
    SOURCES regress_gpu_d3d12_device.c
    CASES
        pipeline_with_all_bindings
        fence_released_early
        fence_of_failed_submission
        render_to_3d_texture_with_mips
        compute_to_3d_texture_with_mips
        generate_mipmaps_for_slices_and_layers
        release_during_render_pass
        release_during_compute_pass
        release_during_copy_pass
        cancel_during_pass
        full_descriptor_heap
        new_descriptor_heap_in_render_pass
        new_descriptor_heap_in_compute_pass
        vertex_buffer_descriptions_in_any_order
        destroy_device_with_window_claimed_twice
        swapchain_property
        swapchain_texture_names
        failed_texture_creation
        serialized_root_signature_released
        failed_compute_pipeline_creation
        structured_buffer_stride
        wait_for_fences_timeout
        pipeline_cache_roundtrip
        pipeline_cache_determinism_and_concurrency
        shared_dxgi_textures
        shared_dxgi_nv12_plane_slice
        allowed_frames_in_flight_one_paces_swapchain
        low_latency_property_pins_dxgi_latency_to_one
        gpu_based_validation_property
)
