# The kernel is replaced by a fake one in this test, only its headers are needed.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SDL_INPUT_LINUXEV OR NOT SDL_DUMMYVIDEO)
    return()
endif()

add_sdl_regression_test(evdev
    SOURCES regress_evdev.c
    CASES
        accented_letters
        accented_unicode_letters
        dead_keys
        initial_slot_coordinates
        lift_during_overflow
        long_device_name
        replace_contact
        replace_contact_during_overflow
        single_touch
        sync_after_overflow
        sync_single_touch_after_overflow
        touchpad_relative_and_scroll
)
