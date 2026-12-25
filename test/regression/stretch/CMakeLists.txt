add_sdl_regression_test(stretch
    SOURCES regress_stretch.c
    CASES
        linear_one_pixel_wide
        linear_large_source_no_step_overflow
        nearest_2x_and_row_reuse
        bmp_int32_min_and_bad_compression
        yuv_p010_chroma_clamp
        premultiply_and_unpremultiply_exact
)
