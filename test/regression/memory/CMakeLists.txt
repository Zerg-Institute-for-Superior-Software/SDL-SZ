add_sdl_regression_test(memory
    SOURCES regress_memory.c
    TIMEOUT 60
    CASES
        size_mul_overflow_boundary
        calloc_overflow_and_oom
        aligned_alloc_pow2_and_nonpow2
        mem_primitives_edge_cases
        cpuinfo_alignment_and_threads
        sandbox_budget_saturation
        test_memory_tracker_concurrency
)
