add_sdl_regression_test(snprintf
    SOURCES regress_snprintf.c
    CASES
        left_justify_truncated
        float_large_precision
        char_truncated
        precision_leading_zero
        left_justify_hex_case
        width_with_precision
        precision_without_terminator
        float_out_of_range
        negative_star
        float_zero_padding_sign
        float_round_to_integer
        short_and_char_integers
        pointer_width
        swprintf_out_of_memory
)
