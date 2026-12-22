add_sdl_regression_test(gpu_webgpu
    SOURCES regress_gpu_webgpu.c
    CASES
        index_buffer_offset
        cancelled_command_buffer
        failed_submission
        upload_order
        cancelled_upload
        unaligned_upload
)
