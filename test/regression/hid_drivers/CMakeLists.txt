# The fake HIDAPI also builds elsewhere, but there other drivers would look for controllers of the machine.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SDL_JOYSTICK OR NOT SDL_HIDAPI_JOYSTICK)
    return()
endif()

add_sdl_regression_test(hid_drivers
    SOURCES regress_hid_drivers.c ../hid_xbox/fakehid.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../hid_xbox"
    CASES
        ps5_short_bluetooth_report
        ps4_rumble_and_led_usb
        ps4_rumble_and_led_bluetooth
        flydigi_stop_rumble_on_close
        flydigi_v2_deferred_identity
        lg4ff_first_report_after_open
        lg4ff_driving_force_ex_axis
        gamesir_first_report
        ps4_empty_calibration
        ps5_empty_gyro_calibration
        sinput_extra_devices
        sinput_single_analog_trigger
        ultimate3_trigger_rumble_property
        8bitdo_short_reports
        sinput_short_reports
        ps5_short_reports
        8bitdo_battery_level
        flydigi_battery_level
        ps4_report_interval_hint
        ps4_enhanced_reports_hint
        ps5_enhanced_reports_hint
        ps5_player_led_hint
        xbox360_player_led_hint
        xbox360w_player_led_hint
        ps4_hints_without_update
        ps5_hints_without_update
        ps5_player_led_hint_before_closing
        xbox360_rejects_bluetooth
)
