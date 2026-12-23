if(NOT SDL_DIALOG)
    return()
endif()

add_sdl_regression_test(dialog_filters
    SOURCES regress_dialog_filters.c
    CASES
        empty_pattern
)
