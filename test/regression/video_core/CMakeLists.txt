add_sdl_regression_test(video_core
    SOURCES regress_video_core.c
    CASES
        desktop_change_after_switching_display
        move_exclusive_fullscreen_window
        fullscreen_refused_by_driver
        fullscreen_mode_refused_by_driver
)
