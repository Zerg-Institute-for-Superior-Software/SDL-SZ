add_sdl_regression_test(xray
    SOURCES regress_xray.c
    CASES
        live_metrics_latency_gpu_audio_allocs
        overlay_render_surface_and_renderer_zero_alloc
        trace_export_json_perfetto_tracy_schema
        trace_ring_multithread_wraparound
        hints_hotkey_and_auto_export_on_quit
        concurrent_lifecycle_and_nan_gpu_timing
)
