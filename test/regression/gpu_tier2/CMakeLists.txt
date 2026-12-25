add_sdl_regression_test(gpu_tier2
    SOURCES regress_gpu_tier2.c
    CASES
        tier2_capability_query_tier1_and_real_device
        bindless_handle_lifecycle_and_debug_validation
        multi_draw_indirect_count_validation_and_dispatch
        async_queues_and_timeline_semaphores
        mesh_pipeline_and_ray_query_as_validation
        draw_call_scaling_50k_instances_benchmark
        concurrent_native_timeline_waiters_no_lost_wakeup
)
