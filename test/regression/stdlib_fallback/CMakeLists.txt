add_sdl_regression_test(stdlib_fallback
    SOURCES regress_stdlib_fallback.c
    CASES
        memcmp_unsigned_bytes
        strchr_high_bytes
        round_to_nearest
        strlcat_wcslcat_unterminated
        strrev_empty_and_single
        strcasecmp_ascii_and_unicode
        qsort_zero_size_and_zero_alloc
)
