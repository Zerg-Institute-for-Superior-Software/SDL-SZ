if(NOT SDL_X11 OR NOT HAVE_X11 OR NOT HAVE_X11_XINPUT)
    return()
endif()

add_sdl_regression_test(x11xinput2
    SOURCES regress_x11xinput2.c
    CASES
        click_in_forgotten_window
        pen_tilt_in_degrees
        pen_motion_with_missing_axes
        pen_proximity_window
        pen_eraser_tool_type
        pen_properties_are_freed
        pen_evdev_pressure_and_proximity
        touch_selection_not_stolen_by_all_devices
)
