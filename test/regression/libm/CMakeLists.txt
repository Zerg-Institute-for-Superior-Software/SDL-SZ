add_sdl_regression_test(libm
    SOURCES regress_libm.c
    CASES
        pow_result_below_one
)
