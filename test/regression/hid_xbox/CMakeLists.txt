# The fake HIDAPI also builds elsewhere, but there other drivers would look for controllers of the machine.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SDL_JOYSTICK OR NOT SDL_HIDAPI_JOYSTICK)
    return()
endif()

add_sdl_regression_test(hid_xbox
    SOURCES regress_hid_xbox.c fakehid.c
    CASES
        gip_rejected_first_fragment
        gip_huge_length
        gip_truncated_fragment
        gip_unfinished_messages
        xboxone_cut_off_header
        bigbutton_wrong_controller
        bigbutton_unopened_controller
        gip_share_button_in_long_report
        gip_guitar_effects_selector
        gip_elite_paddle_held
        gip_elite2_raw_paddle_held
        gip_elite_buttons_without_paddles
        gip_short_input_report
        gip_short_guide_message
        gip_short_elite2_report
        xboxone_short_packets
        gip_metadata_after_reset
        gip_no_metadata_after_reset
        gip_late_metadata
        gip_metadata_without_hello
        gip_no_hello_after_reset
        gip_accessory_without_metadata
        xbox360_config_descriptor
        xbox360_without_interfaces
        gip_chatpad_rollover
        gip_overlong_length
        gip_retries_per_message
        gip_early_end_marker
        gip_padded_packets
        gip_long_type_name
        xboxone_early_chunk_end
        xboxone_serial_with_zeros
        xboxone_short_bluetooth_reports
        gip_high_bits
        gip_no_memory
        xboxone_no_memory
        xboxone_stop_rumble_on_close
        xboxone_stop_bluetooth_rumble_on_close
        gip_stop_rumble_on_close
)
