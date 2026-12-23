add_sdl_regression_test(libm
    SOURCES regress_libm.c
    CASES
        pow_result_below_one
        pow_huge_exponent
        pow_huge_exponent_base_near_one
        scalbn_huge_exponent
)
