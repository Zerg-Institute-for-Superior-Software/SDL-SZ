add_sdl_regression_test(round2_hardening
    SOURCES regress_round2_hardening.c
    CASES
        snprintf_fast_differential
        pclmul_crc32_and_stream_copy
        api_security_guards
)
