add_sdl_regression_test(string_scan
    SOURCES regress_string_scan.c
    CASES
        end_of_text
        mismatch_ends_scan
        char_size
        format_after_char
        digits_beyond_base
        leading_decimal_point
        large_float
        double_size
        width_includes_prefix
        float_and_pointer_width
        white_space_in_format
        unknown_conversion
        bracket_in_set
        white_space_is_text
)
