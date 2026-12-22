# This replaces the GameInput runtime, so the devices are fakes and no real ones are used.
if(NOT SDL_JOYSTICK_GAMEINPUT)
    return()
endif()

add_sdl_regression_test(win_gameinput
    SOURCES regress_win_gameinput.cpp
    CASES
        raw_reports_are_released
        guitar_pickup_selector
)
