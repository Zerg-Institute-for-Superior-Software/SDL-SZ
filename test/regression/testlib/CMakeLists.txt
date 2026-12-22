add_sdl_regression_test(testlib/harness
    SOURCES regress_testlib_harness.c
    CASES
        random_order_of_one_suite
        random_order_of_empty_suite
        destroy_runner
        final_result_of_iterations
        out_of_memory
        timeout_after_failed_setup
)

add_sdl_regression_test(testlib/memory
    SOURCES regress_testlib_memory.c
    DEFINITIONS SDL_ASSERT_LEVEL=2
    CASES
        realloc_of_earlier_block
        realloc_fails
        realloc_address_reused_by_thread
)
