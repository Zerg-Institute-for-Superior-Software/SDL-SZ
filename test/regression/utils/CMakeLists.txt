add_sdl_regression_test(utils
    SOURCES regress_utils.c
    CASES
        uri_without_file_scheme
        uri_too_short
)
