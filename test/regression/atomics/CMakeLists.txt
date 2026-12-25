add_sdl_regression_test(atomics
    SOURCES regress_atomics.c
    CASES
        all_orders_int_u32_ptr
        readonly_page_loads
        mt_acquire_release_spsc
        mt_relaxed_and_weak_cas_counters
)
