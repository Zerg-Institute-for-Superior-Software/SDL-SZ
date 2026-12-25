add_sdl_regression_test(render_gpu
    SOURCES regress_render_gpu.c
    CASES
        out_of_memory_vertices
        custom_shader_address_reused
        planar_texture_properties
        lock_part_of_yuv_texture
        render_target_formats
        wrap_existing_texture
        texture_alpha
        clip_rect_in_viewport
        viewport_after_clip_rect
        fragment_uniform_validation
        streaming_texture_zero_copy
        flush_submits_command_buffer
        streaming_update_reuses_transfer_buffer
        dual_source_blend_mode
)
