if(NOT SDL_RENDER OR NOT SDL_DUMMYVIDEO)
    return()
endif()

add_sdl_regression_test(render_core
    SOURCES regress_render_core.c
    ENVIRONMENT
        SDL_VIDEO_DRIVER=dummy
    CASES
        vsync_of_window_surface
        uniforms_without_memory
        destroy_current_gpu_state
        failed_render_target
        failed_texture_update
        empty_texture_locks
        partly_outside_texture_locks
        window_shape_with_gpu_state
        rotation_by_many_turns
        geometry_negative_indices_and_empty_clip_blendfill
)
