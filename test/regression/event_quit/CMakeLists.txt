# The library may have been built without assertions, so this has its own build of SDL_quit.c
add_sdl_regression_test(event_quit
    SOURCES regress_event_quit.c
    DEFINITIONS SDL_ASSERT_LEVEL=2
    CASES
        signal_while_quit_event_is_sent
)
