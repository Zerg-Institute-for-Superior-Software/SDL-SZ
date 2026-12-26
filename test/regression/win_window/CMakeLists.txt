if(WIN32)
    add_sdl_regression_test(win_window
        SOURCES regress_win_window.c
        CASES
            nolegacy_hint_after_quit
            utility_window_with_parent
            failed_child_window
            failed_utility_window
            recreate_with_children
            recreate_with_shape
            transparent_shape
            display_change_in_fullscreen
            remove_display_while_changing_mode
            drop_unterminated_text
            drop_releases_formats
            drop_out_of_memory
            two_modal_windows
            focusable_external_window
            unfocusable_popup_while_inactive
            text_input_in_popup_menu
            win32_corner_preference
            preferred_system_theme
            opengl_borderless_avoids_ws_popup
            utility_owner_exstyle_noactivate_toolwindow
    )
    if(NOT MSVC)
        # SDL_egl_c.h repeats typedefs of the EGL headers
        target_compile_options(regress_win_window PRIVATE -Wno-typedef-redefinition)
    endif()
endif()
