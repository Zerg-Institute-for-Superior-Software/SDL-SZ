if(NOT SDL_RENDER OR NOT SDL_OFFSCREEN OR NOT (HAVE_OPENGL OR HAVE_OPENGLES))
    return()
endif()

add_sdl_regression_test(render_gl
    SOURCES
        regress_render_gl.c
        gles1_on_gl.c
        render_with_gles1.c
    ENVIRONMENT
        SDL_VIDEO_DRIVER=offscreen
        LIBGL_ALWAYS_SOFTWARE=1
    CASES
        failed_texture_creation
        lock_part_of_yuv_texture
        lock_part_of_updated_texture
        read_pixels_outside_output
        palettes_of_two_renderers
        draw_with_two_renderers
        vsync_of_two_renderers
        switch_to_known_palette
        wrap_existing_texture
        same_clip_rect_on_target
        new_texture_in_old_memory
        texture_without_alpha_on_target
        yuv_texture_on_target
        external_texture_on_target
)
