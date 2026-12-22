if(NOT SDL_JOYSTICK OR NOT SDL_VIRTUAL_JOYSTICK)
    return()
endif()

add_sdl_regression_test(gamepad
    SOURCES regress_gamepad.c
    CASES
        hidapi_sdl2_mapping
)

add_sdl_regression_test(gamepad/xinput
    SOURCES regress_gamepad_xinput.c
    CASES
        mapping_priority
)
