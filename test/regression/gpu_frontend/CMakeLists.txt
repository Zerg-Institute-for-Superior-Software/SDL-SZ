# The GPU API is built again with a driver from the test. SDL_GPU_PRIVATE is how consoles add their own driver.
add_sdl_regression_test(gpu_frontend
    SOURCES
        regress_gpu_frontend.c
        "${SDL3_SOURCE_DIR}/src/gpu/SDL_gpu.c"
    DEFINITIONS SDL_GPU_PRIVATE
    CASES
        blit_in_two_threads
        blit_without_memory
        blit_from_layers_and_slices
        shader_without_createinfo
        sampled_integer_formats
        render_to_layers_and_slices
        compute_pass_with_3d_texture
        viewport_of_mip_level
        negative_scissor
        resource_usage_validation
        create_device_properties_oom
        dual_source_blending_validation
        overflow_and_invalid_enum_guards
        wait_timeouts
        pipeline_cache_validation
        optional_fragment_shader
        transient_texture_validation
)
