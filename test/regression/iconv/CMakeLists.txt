add_sdl_regression_test(iconv
    SOURCES regress_iconv.c
    CASES
        output_byte_order_mark
        input_byte_order_mark
        invalid_utf8_near_end
        lone_surrogate
)
