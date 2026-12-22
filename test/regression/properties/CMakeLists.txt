add_sdl_regression_test(properties
    SOURCES regress_properties.c
    CASES
        quit_cleanup_logs
        quit_cleanup_creates_properties
    TIMEOUT 10
)
