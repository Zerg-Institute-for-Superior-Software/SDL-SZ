# The fake devices also build elsewhere, but there other drivers would look for controllers of the machine.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SDL_JOYSTICK_LINUX)
    return()
endif()

add_sdl_regression_test(joystick_linux
    SOURCES regress_joystick_linux.c
    CASES
        mapping_check_without_device
        mapping_check_out_of_memory
        last_button_and_axis
        last_button_and_axis_classic
        unplug_after_mapping_check
        close_after_mapping_check
)
