add_sdl_regression_test(input
    SOURCES regress_input.c
    CASES
        keysym_without_unicode
        quit_with_animated_cursor
        touch_queries_without_video
        relative_motion_after_resize
        button_released_on_destroyed_window
        finger_down_twice
        finger_up_without_window
        remove_touch_device_with_finger
        quit_with_finger_down
        mouse_emulation_disabled_during_touch
        mouse_emulation_disabled_during_pen_stroke
        touch_emulation_disabled_during_click
        quit_during_click_with_touch_emulation
)
