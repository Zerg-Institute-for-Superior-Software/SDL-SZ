add_sdl_regression_test(simd
    SOURCES regress_simd.c
    TIMEOUT 120
    CASES
        blit_swizzle_and_copy_guard_pages
        blit_colorkey_and_alpha_guard_pages
        fillrect_and_memset_guard_pages
        yuv_to_rgb_guard_pages
        audio_convert_and_resample_guard_pages
        checksum_and_hash_guard_pages
        simd_dispatch_kernels_guard_pages
        stretch_linear_and_qsort_differential
        memory_simd_extended_guard_pages
        surface_blit_yuv_new_simd_guard_pages
)
