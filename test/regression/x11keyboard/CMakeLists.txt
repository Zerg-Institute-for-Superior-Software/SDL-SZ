if(NOT SDL_X11 OR NOT HAVE_X11)
    return()
endif()

add_sdl_regression_test(x11keyboard
    SOURCES regress_x11keyboard.c
    CASES
        preedit_empty_text
        preedit_highlight_only
        preedit_text_without_feedback
        preedit_after_input_method_quit
        preedit_insert_text
        preedit_delete_text
        preedit_text_with_less_feedback
)
