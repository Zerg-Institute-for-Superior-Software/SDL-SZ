# SDL's code for Solaris, compiled on the host
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

add_sdl_regression_test(solaris/time
    SOURCES regress_solaris_time.c
    CASES
        utc_offset
)
