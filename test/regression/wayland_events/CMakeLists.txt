# Runs the Wayland backend against a small compositor in the same process
if(NOT HAVE_WAYLAND)
    return()
endif()

pkg_check_modules(PkgWaylandServer QUIET IMPORTED_TARGET wayland-server>=1.18)
if(NOT TARGET PkgConfig::PkgWaylandServer)
    message(STATUS "libwayland-server was not found, skipping regression test wayland_events")
    return()
endif()

add_sdl_regression_test(wayland_events
    SOURCES regress_wayland_events.c compositor.c
    LIBRARIES PkgConfig::PkgWaylandServer PkgConfig::PkgWaylandClient
    DEFINITIONS TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    CASES
        axis_stop_without_focus
        destroy_window_during_gesture
        gestures_without_hold
        gesture_after_pointer_returns
        destroy_window_before_frame
        remove_seat_with_data_device
        remove_seat_with_text_input
        remove_last_clicked_seat
        remove_clipboard_seat
        remove_primary_selection_seat
        key_after_smaller_keymap
        destroy_window_under_pen
        destroy_window_during_pen_stroke
        remove_tablet
        tablet_with_buttons
        quit_with_tablet_tools
        key_release_older_than_press
        key_repeat_due_before_wait
        shift_before_dead_key_release
        shift_while_dead_key_repeats
        mouse_rect_in_emulated_mode
        mouse_rect_in_high_dpi_window
        mouse_rect_in_fractional_window
        mouse_rect_with_one_row_or_column
        output_mode_change_in_exclusive_fullscreen
        mouse_rect_after_other_constraint
        touch_coordinates
        touch_without_memory
        cancel_touch_on_border
        destroy_window_during_border_touch
)
