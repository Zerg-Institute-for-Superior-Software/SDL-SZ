# SDL's code for the BSDs, compiled on the host against fake headers of these systems.
#
# The tests define the functions and drivers that replace the ones in the static library, so
# the linker takes everything but those from the library.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

function(add_bsd_regression_test NAME)
    add_sdl_regression_test(bsd/${NAME}
        INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/include"
        ${ARGN}
    )
endfunction()

if(SDL_JOYSTICK)
    set(usbhid_definitions HAVE_USBHID_H USBHID_NEW USBHID_UCR_DATA) # CMake finds these on a BSD

    add_bsd_regression_test(joystick
        SOURCES regress_bsd_joystick.c
        DEFINITIONS ${usbhid_definitions}
        CASES
            axis_without_range
            axis_ranges
            axis_past_range
            hat_switch
    )

    add_bsd_regression_test(openbsd_joystick
        SOURCES regress_bsd_joystick.c
        DEFINITIONS ${usbhid_definitions} TEST_OPENBSD
        CASES
            hat_switch
            dpad
    )
endif()

if(SDL_DUMMYVIDEO)
    add_bsd_regression_test(freebsd_keyboard
        SOURCES regress_bsd_freebsd_keyboard.c
        CASES
            lock_state
            altgr_keys
            high_keys
            leaks
            out_of_memory
    )

    add_bsd_regression_test(wscons
        SOURCES regress_bsd_wscons.c
        CASES
            all_keys_up
            leaks
            failed_setup
    )
endif()

if(SDL_DUMMYAUDIO)
    add_bsd_regression_test(sndio
        SOURCES regress_bsd_sndio.c
        CASES
            channels
    )
endif()

add_bsd_regression_test(netbsd_hidapi
    SOURCES regress_bsd_netbsd_hidapi.c
    CASES
        strings_of_unplugged_device
        descriptor_leak
        non_ascii_strings
        indexed_strings
        open_missing_device
        error_messages
)
