if(NOT SDL_JOYSTICK OR NOT SDL_HIDAPI_JOYSTICK)
    return()
endif()

add_sdl_regression_test(hid_rumble
    SOURCES regress_hid_rumble.c
    CASES
        first_use_on_two_threads
)

add_sdl_regression_test(hid_rumble/nothreads
    SOURCES regress_hid_rumble_nothreads.c
    CASES
        synchronous_rumble_without_threads
)
