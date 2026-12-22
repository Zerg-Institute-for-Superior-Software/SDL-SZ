add_sdl_regression_test(timer
    SOURCES regress_timer.c
    CASES
        id_if_callback_removes_timer
        id_if_timer_is_reused
        remove_finished_timer
        remove_timer_while_another_is_added
        very_long_delays
)

if(NOT WIN32)
    # The Windows code with fake system functions
    add_sdl_regression_test(timer/windows
        SOURCES regress_timer_windows.c
        CASES
            delays
            timer_cannot_be_set
    )
endif()
