if(NOT WIN32)
    return()
endif()

add_sdl_regression_test(time_windows
    SOURCES regress_time_windows.c
    CASES
        utc_offset
        utc_offset_at_limits
)
