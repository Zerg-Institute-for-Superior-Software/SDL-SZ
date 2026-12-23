add_sdl_regression_test(video_core
    SOURCES regress_video_core.c
    CASES
        desktop_change_after_switching_display
        move_exclusive_fullscreen_window
        fullscreen_refused_by_driver
        fullscreen_mode_refused_by_driver
        fullscreen_with_mode_of_removed_display
        remove_display_of_fullscreen_window
        leave_fullscreen_on_removed_display
        remove_display_while_changing_fullscreen
        recreate_window_keeps_relative_mouse_mode
        set_fullscreen_mode_reports_failure
        desktop_mode_data_while_fullscreen
        desktop_change_with_emulated_mode
        closest_display_of_far_position
        icc_profile_of_invalid_window
)
