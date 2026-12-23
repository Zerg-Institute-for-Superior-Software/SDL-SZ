add_sdl_regression_test(gpu_vulkan_mem
    SOURCES regress_gpu_vulkan_mem.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../gpu_vulkan_desc"
    CASES
        buffers_created_during_defragmentation
        textures_created_during_defragmentation
        recording_during_defragmentation
        acquiring_during_defragmentation
        reading_during_defragmentation
        uniform_data_during_defragmentation
        large_uniform_data
        uniform_data_range
        compute_storage_textures_bound_again
        sampled_textures_in_compute_pass
        copy_texture_to_buffer
        copy_buffer_to_texture
        mipmaps
        cycled_blit
        cancelled_cycled_texture
        blit_during_defragmentation
        failed_memory_allocation
        failed_memory_mapping
        failed_fence_reset
        failed_submission
        query_buffers
        occlusion_query_offsets
        buffer_image_granularity
)
