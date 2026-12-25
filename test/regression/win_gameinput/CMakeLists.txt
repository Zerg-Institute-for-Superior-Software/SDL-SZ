# This replaces the GameInput runtime, so the devices are fakes and no real ones are used.
if(NOT SDL_JOYSTICK_GAMEINPUT OR NOT SDL_VIDEO_DRIVER_WINDOWS OR NOT SDL_DUMMYVIDEO)
    return()
endif()

add_sdl_regression_test(win_gameinput
    SOURCES regress_win_gameinput.cpp
    CASES
        raw_reports_are_released
        guitar_pickup_selector
        unplug_while_removing
        raw_scancode_of_released_keys
        slow_register_callback_does_not_block_init
)
