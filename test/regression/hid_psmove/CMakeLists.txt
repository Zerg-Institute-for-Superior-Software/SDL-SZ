if(NOT SDL_JOYSTICK OR NOT SDL_HIDAPI_JOYSTICK)
    return()
endif()

add_sdl_regression_test(hid_psmove
    SOURCES regress_hid_psmove.c
    CASES
        wire_layout_and_decoders
        truncated_and_invalid_packets
        zcm1_and_zcm2_inputs_sensors_battery
        effects_dirty_and_keepalive_throttle
)
