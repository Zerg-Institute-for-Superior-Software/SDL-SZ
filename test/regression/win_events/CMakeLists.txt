if(WIN32)
    add_sdl_regression_test(win_events
        SOURCES regress_win_events.c
        CASES
            maximum_size
    )
endif()
