if(NOT (HAVE_RENDER_D3D AND HAVE_RENDER_D3D11 AND HAVE_RENDER_D3D12))
    return()
endif()

add_sdl_regression_test(win_render_d3d
    SOURCES regress_win_render_d3d.c
    CASES
        d3d9_update_odd_row
        d3d12_update_nv12_position
        d3d12_update_nv12_odd_size
        d3d11_update_nv12_odd_size
        d3d9_lock_yuv_part
        d3d11_lock_yuv_part
        d3d12_lock_yuv_part
        d3d12_device_lost_after_update
        d3d11_set_target_after_device_lost
        d3d12_set_target_after_device_lost
        d3d12_device_lost_before_big_frame
        d3d11_vsync_after_failed_recovery
        d3d12_read_after_failed_recovery
        d3d12_resize_after_device_lost
        d3d12_failed_resize
        d3d11_resize_after_device_lost
        d3d11_failed_resize
        d3d11_resize_during_render_target
        d3d11_live_resize_and_flip_discard
        d3d12_textures_after_failed_creation
        d3d12_too_many_textures
        d3d9_palette_scale_modes
        d3d9_read_from_lost_device
        d3d12_fence_event_leak
        d3d12_lock_after_failed_map
        d3d12_update_after_failed_batch
        d3d12_update_after_failed_present
        d3d12_failed_present_with_debug_layer
        d3d12_viewport_resets_scissor_rect
        d3d11_generate_texture_mipmap
)
