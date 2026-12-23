add_sdl_regression_test(utils
    SOURCES regress_utils.c
    CASES
        uri_without_file_scheme
        uri_too_short
        uri_with_host_and_two_slashes
        uri_with_short_host_name
        uri_with_uppercase_scheme
        uri_with_drive
        fraction_of_large_values
        fullscreen_with_huge_refresh_rate
        persistent_string_without_storage
)
