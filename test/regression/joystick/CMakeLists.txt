if(NOT SDL_JOYSTICK OR NOT SDL_VIRTUAL_JOYSTICK)
    return()
endif()

add_sdl_regression_test(joystick
    SOURCES regress_joystick.c
    CASES
        virtual_256_controls
        ignore_hints_while_locked
        malformed_device_lists
        guid_driver_signature
        async_update_during_video_quit
        release_capsense_on_removal
        extended_capsense_types
        name_without_memory
        player_index_bounds_validation
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_sdl_regression_test(joystick/steam_info
        SOURCES regress_joystick_steam_info.c
        CASES
            two_changes_in_a_second
    )
endif()

# The fake devices also build elsewhere, but there other drivers would look for controllers of the machine.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND SDL_JOYSTICK_LINUX AND SDL_HIDAPI_JOYSTICK)
    add_sdl_regression_test(joystick/devices
        SOURCES regress_joystick_devices.c "${SDL_REGRESSION_DIR}/hid_xbox/fakehid.c"
        INCLUDES "${SDL_REGRESSION_DIR}/hid_xbox"
        CASES
            change_ignored_devices
            failed_open
            add_device_with_full_object_table
            async_enumeration_and_open_do_not_stall_updates
    )
endif()
