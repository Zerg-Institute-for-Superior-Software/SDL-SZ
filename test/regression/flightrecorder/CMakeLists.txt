add_sdl_regression_test(flightrecorder
    SOURCES regress_flightrecorder.c
    CASES
        clock_rle_compression_and_replay
        out_of_order_asyncio_replay
        hint_lifecycle_auto_record_replay
        assert_ringbuffer_autodump
        adversarial_truncation_and_fuzz_corpus
        ring_dump_reentrancy_and_nonzero_offset_replay
)
