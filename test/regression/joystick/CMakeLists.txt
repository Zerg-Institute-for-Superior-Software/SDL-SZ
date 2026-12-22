if(NOT SDL_JOYSTICK OR NOT SDL_VIRTUAL_JOYSTICK)
    return()
endif()

add_sdl_regression_test(joystick
    SOURCES regress_joystick.c
    CASES
        virtual_256_controls
)
