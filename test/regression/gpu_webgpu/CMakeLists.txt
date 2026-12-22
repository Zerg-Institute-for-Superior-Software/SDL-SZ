add_sdl_regression_test(gpu_webgpu
    SOURCES regress_gpu_webgpu.c
    CASES
        index_buffer_offset
        cancelled_command_buffer
        failed_submission
        upload_order
        cancelled_upload
        unaligned_upload
        texture_copy
        texture_copy_pitch
        texture_copy_3d
        texture_copy_blocks
        texture_copy_small_texels
        texture_to_buffer_cycle
        depth_test_and_write
        depth_bias
)
