# The fake devices also build elsewhere, but there other drivers would look for controllers of the machine.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SDL_HAPTIC)
    return()
endif()

if(SDL_HAPTIC_LINUX)
    add_sdl_regression_test(haptic/linux
        SOURCES regress_haptic_linux.c
        CASES
            close_one_of_two_devices
            unplug_device
            open_mouse
            find_mouse
            find_mouse_with_lost_device
            spherical_direction
            use_destroyed_effect
            open_out_of_memory
            full_object_table
            long_name
            skip_non_ff_devices
            udev_skips_redundant_event_probe
    )
endif()

if(SDL_HIDAPI_JOYSTICK)
    add_sdl_regression_test(haptic/lg4ff
        SOURCES regress_haptic_lg4ff.c "${SDL_REGRESSION_DIR}/hid_xbox/fakehid.c"
        INCLUDES "${SDL_REGRESSION_DIR}/hid_xbox"
        CASES
            close_while_playing
            use_with_locked_joysticks
            direction_without_steering
            attack_envelope
            fade_envelope
            ramp
            ramp_envelope
            phase_shift
            negative_magnitude
            infinite_iterations
            spherical_direction
            set_autocenter_with_locked_joysticks
            quit_while_playing
            leftover_effects
            update_after_start
            instance_ids
            full_object_table
            no_thread
            open_out_of_memory
    )
endif()
