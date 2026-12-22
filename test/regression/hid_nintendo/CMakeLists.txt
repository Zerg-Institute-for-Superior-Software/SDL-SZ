# The fake HIDAPI also builds elsewhere, but there other drivers would look for controllers of the machine.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT SDL_JOYSTICK OR NOT SDL_HIDAPI_JOYSTICK)
    return()
endif()

add_sdl_regression_test(hid_nintendo
    SOURCES regress_hid_nintendo.c fakehid.c fakeswitch.c
    CASES
        switch_effect_size
)
