if(NOT SDL_JOYSTICK OR NOT SDL_HIDAPI_JOYSTICK)
    return()
endif()

add_sdl_regression_test(hid_steam_parse
    SOURCES regress_hid_steam_parse.c
    CASES
        state_unaligned_and_bounds
        ble_chunks_unaligned_and_bounds
        steamdeck_unaligned_and_bounds
        triton_unaligned_and_bounds
)
