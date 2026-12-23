add_sdl_regression_test(environment
    SOURCES regress_environment.c
    CASES
        created_by_two_threads
        create_out_of_memory
)
