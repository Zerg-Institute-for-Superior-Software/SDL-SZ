add_sdl_regression_test(render_mjpg
    SOURCES regress_render_mjpg.c
    CASES
        nv12_buffer
        broken_images
)
