# The fake devices also build elsewhere, but there other drivers would look for controllers of the machine.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SDL_JOYSTICK_LINUX)
    return()
endif()

add_sdl_regression_test(joystick_linux
    SOURCES regress_joystick_linux.c
    CASES
        mapping_check_without_device
        mapping_check_out_of_memory
        mapping_check_with_full_object_table
        last_button_and_axis
        last_button_and_axis_classic
        sensor_timestamp_wrap
        sensor_without_resolution
        long_name
        long_name_classic
        long_steam_name
        axis_range
        axis_value_out_of_range
        axis_range_with_deadzone
        axis_with_only_deadzone
        axis_with_large_deadzone
        classic_initial_state
        unplug_after_mapping_check
        close_after_mapping_check
        open_out_of_memory
        open_out_of_memory_classic
        add_device_out_of_memory
        usb_descriptor_subtype_parser
)
