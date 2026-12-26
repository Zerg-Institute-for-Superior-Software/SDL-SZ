add_sdl_regression_test(utf8_bounds
    SOURCES regress_utf8_bounds.c
    CASES
        truncated_character_at_end
        utf8strlcpy_continuation_truncation
)
if((USE_GCC OR USE_CLANG) AND NOT MSVC)
    # An optimizer can remove reads that are too far, which would hide them from this test
    target_compile_options(regress_utf8_bounds PRIVATE -O0)
endif()
