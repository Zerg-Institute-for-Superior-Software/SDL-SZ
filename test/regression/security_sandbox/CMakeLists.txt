add_sdl_regression_test(security_sandbox
    SOURCES regress_security_sandbox.c
    CASES
        jailed_storage_capabilities_and_quotas
        jailed_storage_traversal_and_name_bypasses
        jailed_storage_junction_and_symlink_escapes
        jailed_storage_hardlink_blocking
        memory_budgets_surface_and_oom
        memory_budgets_audio_and_clipboard
        sandbox_decode_in_process_bmp_and_wav
        sandbox_decode_subprocess_bmp_and_wav
        sandbox_decode_hint_transparent_routing
        sandbox_decode_subprocess_timeout_kill
        hardened_prevalidation_copy_budget_and_rename_depth
        storage_path_hardening_ads_reserved_and_ctrl
)
