# The DirectInput and HIDAPI devices are fakes, the drivers for others are off, so this ignores the controllers of the machine.
if(NOT SDL_JOYSTICK_DINPUT OR NOT SDL_HAPTIC_DINPUT OR NOT SDL_HIDAPI_JOYSTICK)
    return()
endif()

add_sdl_regression_test(dinput
    SOURCES regress_dinput.c fakedinput.c dinputjoystick.c dinputhaptic.c "${SDL_REGRESSION_DIR}/hid_xbox/fakehid.c"
    INCLUDES "${SDL_REGRESSION_DIR}/hid_xbox"
    CASES
        open_haptic_next_to_hidapi
        effects_are_released
        more_than_two_sliders
        more_than_128_buttons
        effect_duration
        effect_repeat_interval
        more_than_three_axes
        unplug_frees_haptic
        custom_effect_without_memory
        haptic_mouse
)
