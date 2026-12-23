add_sdl_regression_test(stdlib_fallback
    SOURCES regress_stdlib_fallback.c
    CASES
        memcmp_unsigned_bytes
        strchr_high_bytes
        round_to_nearest
)
