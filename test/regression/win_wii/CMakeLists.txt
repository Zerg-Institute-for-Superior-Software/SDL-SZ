if(NOT WIN32 OR NOT SDL_HIDAPI_JOYSTICK)
    return()
endif()

add_sdl_regression_test(win_wii
    SOURCES regress_win_wii.c
    CASES
        sensors_after_reopening
        ir_pointer_mouse_and_hints
)
