add_sdl_regression_test(properties
    SOURCES regress_properties.c
    CASES
        quit_cleanup_logs
        quit_cleanup_creates_properties
        concurrent_destroy_no_double_free
        hashtable_clear_and_remove_value
    TIMEOUT 15
)
