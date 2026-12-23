add_sdl_regression_test(objects
    SOURCES regress_objects.c
    CASES
        first_object
        create_window
        create_renderer
        create_texture
        open_joystick
        open_gamepad
        open_sensor
        create_thread
)
