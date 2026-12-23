if(NOT WIN32 OR NOT SDL_HIDAPI_JOYSTICK)
    return()
endif()

add_sdl_regression_test(win_gamesir
    SOURCES regress_win_gamesir.c
    CASES
        two_usb_controllers
        two_bluetooth_controllers
        two_controllers_with_collections
        controllers_without_container_id
)
