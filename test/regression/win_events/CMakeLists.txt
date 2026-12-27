if(WIN32)
    add_sdl_regression_test(win_events
        SOURCES regress_win_events.c
        CASES
            maximum_size
            erase_background_gdi_objects
            popup_menu_loses_focus
            borderless_maximize_minmaxinfo
            borderless_nccalcsize_maximize
            pointer_pen_and_mouse_handling
            keyboard_focus_resync_nonzero_windowid
            transparent_hit_region
            borderless_resize_modal_with_text_input
            captured_rbuttonup_outside_client_no_context_menu
    )
    target_include_directories(regress_win_events SYSTEM PRIVATE "${SDL3_SOURCE_DIR}/src/video/khronos")

    add_sdl_regression_test(win_events/wait
        SOURCES regress_win_events_wait.c
        CASES
            timeout_not_shortened
    )
    # Like in the library, or some compilers warn about its typedefs
    target_include_directories(regress_win_events_wait SYSTEM PRIVATE "${SDL3_SOURCE_DIR}/src/video/khronos")

    add_sdl_regression_test(win_events/keyboard
        SOURCES regress_win_events_keyboard.c
        CASES
            raw_keyboard_and_popup_menu
    )
    target_include_directories(regress_win_events_keyboard SYSTEM PRIVATE "${SDL3_SOURCE_DIR}/src/video/khronos")
endif()
