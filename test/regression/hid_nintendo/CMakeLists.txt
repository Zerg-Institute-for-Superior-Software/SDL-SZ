# The fake HIDAPI also builds elsewhere, but there other drivers would look for controllers of the machine.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SDL_JOYSTICK OR NOT SDL_HIDAPI_JOYSTICK)
    return()
endif()

add_sdl_regression_test(hid_nintendo
    SOURCES regress_hid_nintendo.c driver_switch.c driver_wii.c fakehid.c fakeswitch.c fakeswitch2.c fakewii.c
    CASES
        reconnect_open_joystick
        reconnect_before_opening
        reconnect_half_of_pair
        reconnect_not_after_timeout
        switch_colors
        switch_colors_absent
        switch_colors_short
        switch_colors_wrong_address
        pair_colors
        switch_calibration
        switch_calibration_padding
        switch_calibration_factory
        switch_effect_size
        switch_player_led_hint
        switch_enable_sensors_while_idle
        switch_enhanced_reports_hint
        switch_home_led_hint
        switch_unplug_while_opening
        switch_held_while_opening
        switch_simple_report_held_while_opening
        switch_input_only_held_while_opening
        pair_player_leds
        pair_serial
        switch2_player_led_hint
        switch2_gyro_speed
        switch2_gyro_enabled_again
        switch2_joycon_right_stick
        switch2_sensor_timestamps
        switch2_held_while_opening
        switch2_hd_rumble_effect
        switch2_hd_rumble_combined_and_close
        wii_change_extension
        wii_idle_before_opening
        wii_interrupted_connection
        wii_player_led_hint
        wii_nunchuk
        gamecube_reconnect_adapter
        gamecube_stop_rumble_on_quit
)
