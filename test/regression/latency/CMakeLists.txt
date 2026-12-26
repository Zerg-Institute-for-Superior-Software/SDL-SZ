add_sdl_regression_test(latency
    SOURCES regress_latency.c
    CASES
        marker_lifecycle_and_percentiles
        wait_latency_sleep_pacing_and_vrr
        raw_input_ring_fifo_wrap_and_drop
        raw_input_ring_8khz_multithread_zero_alloc
        hint_auto_enable_and_window_cleanup
        raw_input_ring_64bit_timestamp_no_wrap
        frame_pacer_fixed_step_and_refresh_snap
        hashtable_fixed_key_and_shared_hashers
        messagebox_dispatched_to_main_thread
)
