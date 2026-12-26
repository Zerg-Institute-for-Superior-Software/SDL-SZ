add_sdl_regression_test(audiodsp
    SOURCES regress_audiodsp.c
    CASES
        hrtf_3d_spatial_itd_attenuation_and_simd_vs_scalar
        biquad_reverb_limiter_nan_inf_denormal_hardening
        rt_audio_graph_zero_alloc_and_concurrent_param_sweep
        audio_to_haptics_switch2_dualsense_and_virtual_gamepad
        hrtf_doppler_itd_surround_reverb_and_haptics_edge_cases
        hrtf_rear_itd_basis_inplace_simd_parity_and_surround_haptics
)
