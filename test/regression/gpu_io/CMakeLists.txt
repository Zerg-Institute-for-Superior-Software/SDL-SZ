add_sdl_regression_test(gpu_io
    SOURCES regress_gpu_io.c
    CASES
        codec_lz4_roundtrip_and_fuzz
        codec_gdeflate_roundtrip_and_fuzz
        validation_bounds_and_overflow
        zero_copy_file_to_buffer_and_texture
        chunked_large_buffer_streaming
        compressed_lz4_gdeflate_and_custom_codecs
        storage_container_streaming
        untrusted_files_and_error_handling
        cancellation_and_teardown_safety
        native_backend_fastpath_and_fallback
        shared_asyncio_queue_and_multithread_enqueue
        real_gpu_e2e_and_benchmark
)
