# The fake HIDAPI also builds elsewhere, but there other drivers would look for controllers of the machine.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SDL_JOYSTICK OR NOT SDL_HIDAPI_JOYSTICK)
    return()
endif()

add_sdl_regression_test(hid_valve
    SOURCES regress_hid_valve.c ../hid_xbox/fakehid.c
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../hid_xbox"
    CASES
        steam_ble_endless_answer
        steam_attributes_length
        hori_short_reports
        triton_stick_range
        deck_stick_range
        triton_sensor_timestamps
        triton_rumble_after_reconnect
        triton_held_while_opening
        deck_held_while_opening
        steam_dongle_pairing
        triton_other_vendor
        hori_serial_leak
        hori_serial_after_reopening
        hori_battery_range
        triton_battery_range
        hori_first_report
        steam_dongle_no_memory
)
