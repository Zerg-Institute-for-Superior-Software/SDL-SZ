add_sdl_regression_test(pathwatch
    SOURCES regress_pathwatch.c
    CASES
        param_validation_and_quit_cycle
        directory_create_modify_rename_remove
        single_file_modify_and_remove_self
        multi_watcher_same_path_and_reentrant_callback
        concurrent_init_add_remove_stress
        callback_add_during_quit_no_deadlock
        burst_overflow_keeps_watch_alive
)
