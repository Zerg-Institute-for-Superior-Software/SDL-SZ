if(NOT WIN32 OR NOT SDL_HIDAPI)
    return()
endif()

add_sdl_regression_test(win_hidapi
    SOURCES regress_win_hidapi.c
    CASES
        write_after_timeout
        descriptor_nested_collections
)
