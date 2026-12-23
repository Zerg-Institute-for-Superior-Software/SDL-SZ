add_sdl_regression_test(blit_colorkey
    SOURCES regress_blit_colorkey.c
    CASES
        matching_2bpp_and_4bpp
        unaligned_matching_blits
)
