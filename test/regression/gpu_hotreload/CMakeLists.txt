add_sdl_regression_test(gpu_hotreload
    SOURCES regress_gpu_hotreload.c
    CASES
        syntax_error_rollback_fix_and_atomic_swap
        include_dependency_edit_triggers_reload
        deferred_retirement_prevents_uaf_during_active_rendering
        compute_pipeline_hotreload_and_clean_teardown
        pipeline_created_after_shader_hotreload_uses_active_handle
        depth_only_pipeline_hotreload_without_fragment_shader
)
