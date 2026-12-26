add_sdl_regression_test(surface_blit_yuv
    SOURCES regress_surface_blit_yuv.c
    TIMEOUT 60
    CASES
        surface_edge_cases_and_bounds
        surface_scale_9grid_tiled_rotate
        blit_safety_and_correctness
        yuv_safety_and_edge_cases
)
