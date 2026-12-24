add_sdl_regression_test(zero_alloc
    SOURCES regress_zero_alloc.c
    TIMEOUT 60
    CASES
        events_push_poll_zero_alloc
        surface_blit_and_fill_zero_alloc
        audio_mix_and_stream_zero_alloc
        flightrecorder_ringbuffer_zero_alloc
        sandbox_memory_budget_zero_alloc
        renderer_software_steady_state_zero_alloc
)
