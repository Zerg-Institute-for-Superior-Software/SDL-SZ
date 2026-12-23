if(NOT WIN32 OR NOT SDL_HIDAPI_JOYSTICK)
    return()
endif()

add_sdl_regression_test(win_ps3
    SOURCES regress_win_ps3.c
    CASES
        player_index_out_of_range
)
