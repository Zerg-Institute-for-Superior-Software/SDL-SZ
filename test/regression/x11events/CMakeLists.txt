if(NOT SDL_X11 OR NOT HAVE_X11)
    return()
endif()

add_sdl_regression_test(x11events
    SOURCES regress_x11events.c
    CASES
        drag_source_gone_on_enter
        drag_source_gone_on_position
        drag_source_gone_on_refusal
        drag_source_gone_after_drop
        drag_types_with_format_8
        drag_types_that_are_no_atoms
        drag_data_refused
        drag_data_refused_after_a_drop
        drag_dropped_without_usable_type
        clipboard_targets_with_format_8
        clipboard_targets_that_are_no_atoms
        clipboard_targets_out_of_memory
        clipboard_refused_after_paste
        clipboard_unanswered_after_paste
        clipboard_set_before_loss_is_noticed
        primary_selection_set_before_loss_is_noticed
        clipboard_set_before_targets_arrive
        primary_selection_after_late_targets
        primary_selection_after_late_clipboard
        long_text_from_input_method
        window_state_with_format_8
        frame_extents_with_format_8
        window_manager_check_with_format_8
        last_keycode_without_xkb
        last_keycode_with_xkb
        text_input_in_popup_menu
        dead_key_in_popup_menu
        keymap_out_of_memory
        move_window_with_child_windows
        content_scale_from_xsettings
        xsettings_added_and_removed_together
)

# The cases change the clipboard, the keyboard layout and the settings of the X server, so they can't run at the same time
get_property(x11events_tests DIRECTORY PROPERTY TESTS)
set_tests_properties(${x11events_tests} PROPERTIES RESOURCE_LOCK x11_server)
