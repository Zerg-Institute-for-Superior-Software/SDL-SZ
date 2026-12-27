add_sdl_regression_test(gpu_vulkan_desc
    SOURCES regress_gpu_vulkan_desc.c
    DEFINITIONS "SDL_GPU_HEADER=\"${SDL3_SOURCE_DIR}/include/SDL3/SDL_gpu.h\""
    CASES
        shader_binding_order
        pipelines_with_different_write_bindings
        draw_with_all_bindings
        unused_resolve_texture
        resolve_another_color_target
        formats_reported_as_color_targets
        choose_between_two_gpus
        failed_graphics_pipeline
        failed_descriptor_set_layout
        failed_3d_color_target
        failed_device_creation
        missing_global_function
        vulkan_library_unloaded
        failed_uniform_buffers_of_device
        no_uniform_buffer_for_data
        no_uniform_buffer_for_pipeline
        out_of_memory_buffers
        out_of_memory_device
        out_of_memory_command_buffers
        out_of_memory_textures
        out_of_memory_pipelines
        out_of_memory_draw
        vulkan_errors_during_draw
        memory_block_with_gap
        framebuffers_of_released_texture
        released_resources_without_memory
        release_without_memory
        cycled_resources_without_memory
        defragmentation_without_memory
        documented_glsl_declarations
        single_instance_creation
        integer_color_target_clears
        storage_read_format_and_layout
        command_pool_and_buffer_debug_names
        pipeline_cache_roundtrip
        transient_texture_usage_and_memory
        strip_restart
        gpu_based_validation_instance_feature
)

# The exhaustive command-buffer allocation sweep can exceed 30 seconds on Windows CI.
if(WIN32 AND SDLTEST_TIMEOUT_MULTIPLIER LESS 3)
    set_tests_properties("regression/gpu_vulkan_desc/out_of_memory_command_buffers" PROPERTIES TIMEOUT 90)
endif()
