add_sdl_regression_test(audio_stream
    SOURCES regress_audio_stream.c
    CASES
        close_device_while_destroying
        mixer_and_f32_cvt_saturation_and_alignment
        resampler_extreme_rates_and_unaligned_chmap
        audioqueue_atomic_oom_and_null_read
        simd_channel_cvt_planar_interleave_resampler_and_hardening
)
