if(NOT SDL_X11 OR NOT HAVE_X11)
    return()
endif()

add_sdl_regression_test(x11toolkit
    SOURCES regress_x11toolkit.c
    CASES
        tab_without_default_button
        fribidi_invalid_utf8
        fribidi_frees_buffers
        no_xrandr_library
        other_video_driver
        shared_memory_failure
        scale_becomes_fractional
        scale_becomes_whole
        scale_without_icon_font
        scale_with_window_manager
        layout_after_scale_change
        no_font_set
        thai_without_libthai
        thai_without_converter
        thai_between_latin
        text_out_of_memory
        closed_without_button
        locale_after_failure
        box_out_of_memory
        box_text_out_of_memory
        persian_is_right_to_left
        frees_preferred_locales
        centered_on_parent
        centered_on_primary_monitor
        no_primary_monitor_info
        no_monitor_position
        repaint_without_shared_pixmaps
)

add_sdl_regression_test(x11toolkit_no_libthai
    SOURCES regress_x11toolkit_no_libthai.c
    CASES
        thai_text_is_visible
)

# The boxes of two cases can cover each other, so they can't run at the same time
get_property(x11toolkit_tests DIRECTORY PROPERTY TESTS)
set_tests_properties(${x11toolkit_tests} PROPERTIES RESOURCE_LOCK x11_server)
