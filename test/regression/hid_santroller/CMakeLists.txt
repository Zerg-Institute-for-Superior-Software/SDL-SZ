if(NOT SDL_JOYSTICK OR NOT SDL_HIDAPI_JOYSTICK)
    return()
endif()

add_sdl_regression_test(hid_santroller
    SOURCES regress_hid_santroller.c
    CASES
        truncated_packets_all_handlers
        new_format_unaligned_le
        gh_guitar_whammy_bounds
        old_handlers_ubsan_clean
        guid_signature_subtype_decoding
)
